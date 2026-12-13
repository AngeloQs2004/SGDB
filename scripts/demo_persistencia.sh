#!/usr/bin/env bash
# Demo corta de persistencia: los datos viven en disco, no en la memoria del servidor.
# Crea una base pequeña en una carpeta temporal, la consulta, apaga el servidor,
# lo vuelve a levantar y obtiene exactamente lo mismo.
#
# Uso (desde la raíz del repositorio):
#   ./scripts/demo_persistencia.sh [--puerto N] [--build DIR] [--sin-pausa]

set -u

PUERTO=5434
BUILD=build
PAUSA=1
[ -t 0 ] || PAUSA=0

while [ $# -gt 0 ]; do
  case "$1" in
    --puerto) PUERTO="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --sin-pausa) PAUSA=0; shift ;;
    -h|--help) sed -n '2,7p' "$0"; exit 0 ;;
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
ejecutar() { echo "${C_CMD}\$ $*${C_0}"; "$@"; }

for x in db_server db_client db_populate; do
  [ -x "$BUILD/$x" ] || { echo "${C_ERR}falta $BUILD/$x: compila primero${C_0}"; exit 1; }
done

RAIZ="$(mktemp -d -t sgdb_persistencia.XXXXXX)"
LOG="$RAIZ/servidor.log"
PID_SERVIDOR=""
limpiar() {
  [ -n "$PID_SERVIDOR" ] && kill -INT "$PID_SERVIDOR" 2>/dev/null && wait "$PID_SERVIDOR" 2>/dev/null
  rm -rf "$RAIZ"
}
trap limpiar EXIT
trap 'exit 130' INT TERM

levantar() {
  if (exec 3<>"/dev/tcp/127.0.0.1/$PUERTO") 2>/dev/null; then
    echo "${C_ERR}el puerto $PUERTO ya está en uso: usa --puerto${C_0}"; exit 1
  fi
  echo "${C_CMD}\$ $BUILD/db_server -d $RAIZ -p $PUERTO $* &${C_0}"
  "$BUILD/db_server" -d "$RAIZ" -p "$PUERTO" "$@" >"$LOG" 2>&1 &
  PID_SERVIDOR=$!
  for _ in $(seq 1 50); do
    grep -q "Ctrl+C para detener" "$LOG" 2>/dev/null && break
    kill -0 "$PID_SERVIDOR" 2>/dev/null || break
    sleep 0.1
  done
  kill -0 "$PID_SERVIDOR" 2>/dev/null || { echo "${C_ERR}el servidor no arrancó:${C_0}"; cat "$LOG"; exit 1; }
  echo "  servidor PID $PID_SERVIDOR"
}
apagar() {
  echo "${C_CMD}\$ kill -INT $PID_SERVIDOR   (Ctrl+C)${C_0}"
  kill -INT "$PID_SERVIDOR"; wait "$PID_SERVIDOR" 2>/dev/null
  tail -n 1 "$LOG" | sed 's/^/  /'
  kill -0 "$PID_SERVIDOR" 2>/dev/null || nota "el proceso $PID_SERVIDOR ya no existe: su memoria se liberó"
  PID_SERVIDOR=""
}
CONSULTA="SELECT id, nombre, edad, nota FROM estudiantes;"
consultar() {  # guarda la tabla (sin la línea de tiempos) en $1
  echo "${C_CMD}minidb> $CONSULTA${C_0}"
  "$BUILD/db_client" -p "$PUERTO" -e "$CONSULTA" 2>&1 | tee "$1.full" | sed 's/^/  /'
  grep -v "ejecución:" "$1.full" >"$1"
}

# ------------------------------------------------------------------ 1
titulo "Crear una base nueva en disco"
ejecutar "$BUILD/db_populate" -r "$RAIZ" --estudiantes 5 --cursos 3 --matriculas 5 --seed 7 | sed 's/^/  /'
ls -l "$RAIZ/data" | tail -n +2 | awk '{printf "  %-18s %6d bytes = %d páginas de 4096\n", $9, $5, $5/4096}'
nota "cada tabla es un archivo .tbl; su tamaño siempre es múltiplo de 4096 (una página)"
pausa

# ------------------------------------------------------------------ 2
titulo "Lo que hay físicamente en el archivo"
TBL="$RAIZ/data/estudiantes.tbl"
ejecutar xxd -l 32 "$TBL" | sed 's/^/  /'
nota "página 0: magic 'MIND', versión $(od -An -tu2 -j4 -N2 "$TBL" | tr -d ' '), página de $(od -An -tu2 -j6 -N2 "$TBL" | tr -d ' ') bytes, $(od -An -tu4 -j8 -N4 "$TBL" | tr -d ' ') páginas"
ejecutar xxd -s 4096 -l 64 "$TBL" | sed 's/^/  /'
nota "página 1: el catálogo (esquema de la tabla) también está guardado en el archivo"
pausa

# ------------------------------------------------------------------ 3
titulo "Primer servidor: consultar y apagar"
sha256sum "$RAIZ"/data/*.tbl >"$RAIZ/huellas"
levantar
consultar "$RAIZ/antes"
NOMBRE=$(sed -n '4p' "$RAIZ/antes" | awk -F'|' '{gsub(/^ +| +$/, "", $3); print $3}')
apagar
pausa

# ------------------------------------------------------------------ 4
titulo "Los datos siguen en el disco con el servidor apagado"
echo "${C_CMD}\$ grep -c -a \"$NOMBRE\" estudiantes.tbl${C_0}"
echo "  $(grep -c -a "$NOMBRE" "$TBL") coincidencia(s)"
nota "'$NOMBRE' está escrito en el archivo, no en la RAM de ningún proceso"
pausa

# ------------------------------------------------------------------ 5
titulo "Segundo servidor (proceso nuevo, solo 2 páginas en RAM)"
levantar --frames 2
consultar "$RAIZ/despues"
apagar
echo
if diff -q "$RAIZ/antes" "$RAIZ/despues" >/dev/null; then
  echo "${C_OK}  ✔ resultado idéntico antes y después del reinicio${C_0}"
else
  echo "${C_ERR}  ✘ los resultados difieren:${C_0}"; diff "$RAIZ/antes" "$RAIZ/despues"
fi
if sha256sum -c --quiet "$RAIZ/huellas" >/dev/null 2>&1; then
  echo "${C_OK}  ✔ archivos .tbl intactos (mismo SHA-256)${C_0}"
else
  echo "${C_ERR}  ✘ algún archivo .tbl cambió${C_0}"
fi
nota "con --frames 2 el buffer pool trae las páginas desde el disco bajo demanda"
echo
echo "${C_OK}Demo de persistencia terminada.${C_0}"
