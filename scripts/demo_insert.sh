#!/usr/bin/env bash
# Demo de INSERT y CREATE TABLE con dos clientes: un primer cliente se conecta al
# servidor e inserta un registro; después un segundo cliente, con otra conexión,
# ejecuta un SELECT y ve el registro que insertó el primero. Luego se crea una
# tabla nueva desde SQL y al final se reinicia el servidor para mostrar que la
# fila y la tabla quedaron escritas en disco.
#
# Trabaja sobre una copia de data/ y del catálogo en una carpeta temporal: los
# .tbl y el esquema.csv del repositorio no se modifican.
#
# Uso (desde la raíz del repositorio):
#   ./scripts/demo_insert.sh [--puerto N] [--build DIR] [--sin-pausa]

set -u

PUERTO=5435
BUILD=build
PAUSA=1
[ -t 0 ] || PAUSA=0

while [ $# -gt 0 ]; do
  case "$1" in
    --puerto) PUERTO="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --sin-pausa) PAUSA=0; shift ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) echo "opción desconocida: $1" >&2; exit 2 ;;
  esac
done

cd "$(dirname "$0")/.." || exit 1

if [ -t 1 ]; then
  C_TIT=$'\e[1;37;44m'; C_CMD=$'\e[1;33m'; C_OK=$'\e[1;32m'; C_NOTA=$'\e[36m'; C_ERR=$'\e[1;31m'; C_0=$'\e[0m'
else
  C_TIT=''; C_CMD=''; C_OK=''; C_NOTA=''; C_ERR=''; C_0=''
fi

PASO=0
titulo() { PASO=$((PASO + 1)); echo; echo "${C_TIT} PASO ${PASO} · $1 ${C_0}"; }
nota() { echo "${C_NOTA}  ↳ $1${C_0}"; }
pausa() { [ "$PAUSA" -eq 1 ] && read -r -p "${C_NOTA}  [Enter para continuar]${C_0}" _ </dev/tty; }

for x in db_server db_client; do
  [ -x "$BUILD/$x" ] || { echo "${C_ERR}falta $BUILD/$x: compila primero${C_0}"; exit 1; }
done
[ -d data ] || { echo "${C_ERR}falta la carpeta data/ (ejecuta db_populate)${C_0}"; exit 1; }

RAIZ="$(mktemp -d -t sgdb_insert.XXXXXX)"
LOG="$RAIZ/servidor.log"
PID_SERVIDOR=""
limpiar() {
  [ -n "$PID_SERVIDOR" ] && kill -INT "$PID_SERVIDOR" 2>/dev/null && wait "$PID_SERVIDOR" 2>/dev/null
  rm -rf "$RAIZ"
}
trap limpiar EXIT
trap 'exit 130' INT TERM

cp -r data "$RAIZ/data"
cp semantic_analyzer/catalog/esquema.csv "$RAIZ/esquema.csv"  # CREATE TABLE escribe aquí

levantar() {
  if (exec 3<>"/dev/tcp/127.0.0.1/$PUERTO") 2>/dev/null; then
    echo "${C_ERR}el puerto $PUERTO ya está en uso: usa --puerto${C_0}"; exit 1
  fi
  echo "${C_CMD}\$ $BUILD/db_server -c <copia del catálogo> -d <copia de data> -p $PUERTO &${C_0}"
  "$BUILD/db_server" -c "$RAIZ/esquema.csv" -d "$RAIZ" -p "$PUERTO" >"$LOG" 2>&1 &
  PID_SERVIDOR=$!
  for _ in $(seq 1 50); do
    grep -q "Ctrl+C para detener" "$LOG" 2>/dev/null && break
    kill -0 "$PID_SERVIDOR" 2>/dev/null || break
    sleep 0.1
  done
  kill -0 "$PID_SERVIDOR" 2>/dev/null || { echo "${C_ERR}el servidor no arrancó:${C_0}"; cat "$LOG"; exit 1; }
  echo "  servidor PID $PID_SERVIDOR"
  grep -E "registros" "$LOG" | sed 's/^/  /'
}
apagar() {
  echo "${C_CMD}\$ kill -INT $PID_SERVIDOR   (Ctrl+C)${C_0}"
  kill -INT "$PID_SERVIDOR"; wait "$PID_SERVIDOR" 2>/dev/null
  PID_SERVIDOR=""
}

# Ejecuta una sentencia como un cliente nuevo (una conexión TCP propia) y muestra
# lo que el servidor registró de esa sesión: el número que el servidor le asigna a
# cada conexión prueba que son clientes distintos.
cliente() {  # $1 = quién, $2 = sentencia, [$3 = archivo donde guardar la salida]
  local antes salida
  antes=$(wc -l <"$LOG")
  echo "${C_CMD}[$1] minidb> $2${C_0}"
  salida=$("$BUILD/db_client" -p "$PUERTO" -e "$2" 2>&1)
  echo "$salida" | sed 's/^/  /'
  [ -n "${3:-}" ] && echo "$salida" | grep -v "ejecución:" >"$3"
  sleep 0.2  # el servidor escribe el cierre de la sesión justo después de responder
  tail -n +"$((antes + 1))" "$LOG" | grep -E "conectado|cliente" | sed 's/^/  servidor: /'
}

FILA="INSERT INTO estudiantes VALUES (2001, 'Angel Quispe', 21, 17.5, TRUE, 'Ciencia de la Computación');"
CONSULTA="SELECT * FROM estudiantes WHERE id = 2001;"

# ------------------------------------------------------------------ 1
titulo "Levantar el servidor"
levantar
nota "estudiantes tiene ids 1..2000: el id 2001 todavía no existe"
pausa

# ------------------------------------------------------------------ 2
titulo "Antes del INSERT: nadie ve el id 2001"
cliente "otro cliente" "$CONSULTA"
pausa

# ------------------------------------------------------------------ 3
titulo "Un primer cliente se conecta e inserta un registro"
cliente "primer cliente" "$FILA"
nota "el INSERT toma el lock exclusivo de la tabla, escribe la fila y la indexa en el B+ Tree"
pausa

# ------------------------------------------------------------------ 4
titulo "Un segundo cliente (otra conexión) consulta lo que insertó el primero"
cliente "segundo cliente" "$CONSULTA" "$RAIZ/visto"
if grep -q "Angel Quispe" "$RAIZ/visto"; then
  echo "${C_OK}  ✔ el segundo cliente ve el registro insertado por el primero${C_0}"
else
  echo "${C_ERR}  ✘ el segundo cliente no ve el registro${C_0}"
fi
pausa

# ------------------------------------------------------------------ 5
titulo "Errores: la clave primaria y los tipos se validan"
cliente "otro cliente" "INSERT INTO estudiantes VALUES (2001, 'Otro', 20, 15.0, FALSE, 'Civil');"
cliente "otro cliente" "INSERT INTO estudiantes VALUES (2002, 'Pedro', 'veinte', 15.0, FALSE, 'Civil');"
cliente "otro cliente" "INSERT INTO estudiantes VALUES (2002, 'Pedro');"
pausa

# ------------------------------------------------------------------ 6
titulo "Crear una tabla nueva desde SQL"
cliente "un cliente" "CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, sueldo FLOAT);"
cliente "otro cliente" "INSERT INTO profesores VALUES (1, 'Ana Torres', 3500.5);"
cliente "otro cliente" "CREATE TABLE profesores (id INT PRIMARY KEY);"
ls -l "$RAIZ/data/profesores.tbl" | awk '{printf "  %s: %d bytes = %d páginas de 4096\n", "profesores.tbl", $5, $5/4096}'
nota "5 páginas: cabecera, catálogo, primera página del heap, cabecera del B+ Tree y su hoja raíz vacía"
echo "${C_CMD}\$ tail -4 esquema.csv${C_0}"
tail -4 "$RAIZ/esquema.csv" | sed 's/^/  /'
nota "la tabla se agregó al catálogo: existirá al reiniciar"
pausa

# ------------------------------------------------------------------ 7
titulo "Reiniciar el servidor: la fila y la tabla quedaron en disco"
apagar
levantar
cliente "cliente nuevo" "$CONSULTA" "$RAIZ/tras_reinicio"
cliente "cliente nuevo" "SELECT * FROM profesores;"
apagar
echo
if diff -q "$RAIZ/visto" "$RAIZ/tras_reinicio" >/dev/null; then
  echo "${C_OK}  ✔ el registro sigue ahí después del reinicio${C_0}"
else
  echo "${C_ERR}  ✘ el resultado cambió tras el reinicio:${C_0}"; diff "$RAIZ/visto" "$RAIZ/tras_reinicio"
fi
echo
echo "${C_OK}Demo de INSERT y CREATE TABLE terminada.${C_0}"
