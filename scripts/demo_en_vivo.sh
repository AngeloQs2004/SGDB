#!/usr/bin/env bash
# Demo corta en vivo del SGDB: compila, levanta el servidor y recorre el guion
# mostrando cada comando antes de ejecutarlo y su salida real.
#
# Uso (desde la raíz del repositorio):
#   ./scripts/demo_en_vivo.sh [--puerto N] [--build DIR] [--sin-compilar] [--sin-pausa]
#
#   --puerto N      puerto del servidor (por defecto 5433; el 5432 suele ser de PostgreSQL)
#   --build DIR     carpeta de compilación (por defecto build)
#   --sin-compilar  usa los ejecutables ya compilados
#   --sin-pausa     no espera Enter entre pasos

set -u

PUERTO=5433
BUILD=build
COMPILAR=1
PAUSA=1
[ -t 0 ] || PAUSA=0

while [ $# -gt 0 ]; do
  case "$1" in
    --puerto) PUERTO="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --sin-compilar) COMPILAR=0; shift ;;
    --sin-pausa) PAUSA=0; shift ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) echo "opción desconocida: $1" >&2; exit 2 ;;
  esac
done

cd "$(dirname "$0")/.." || exit 1

# ---------------------------------------------------------------- presentación
if [ -t 1 ]; then
  C_TIT=$'\e[1;37;44m'; C_CMD=$'\e[1;33m'; C_OK=$'\e[1;32m'; C_NOTA=$'\e[36m'; C_ERR=$'\e[1;31m'; C_0=$'\e[0m'
else
  C_TIT=''; C_CMD=''; C_OK=''; C_NOTA=''; C_ERR=''; C_0=''
fi

PASO=0
titulo() {
  PASO=$((PASO + 1))
  echo
  echo "${C_TIT} PASO ${PASO} · $1 ${C_0}"
}
nota() { echo "${C_NOTA}  ↳ $1${C_0}"; }
pausa() {
  if [ "$PAUSA" -eq 1 ]; then
    read -r -p "${C_NOTA}  [Enter para continuar]${C_0}" _ </dev/tty
  fi
}
# Muestra el comando y luego lo ejecuta.
ejecutar() {
  echo "${C_CMD}\$ $*${C_0}"
  "$@"
}
# Consulta de un cliente: muestra siempre la sentencia y luego la respuesta del
# servidor; con un segundo argumento N, solo las últimas N líneas de la respuesta.
consulta() {
  echo "${C_CMD}minidb> $1${C_0}"
  if [ $# -ge 2 ]; then
    "$BUILD/db_client" -p "$PUERTO" -e "$1" 2>&1 | tail -n "$2" | sed 's/^/  /'
  else
    "$BUILD/db_client" -p "$PUERTO" -e "$1" 2>&1 | sed 's/^/  /'
  fi
}

LOG_SERVIDOR="$(mktemp -t sgdb_servidor.XXXXXX)"
PID_SERVIDOR=""
limpiar() {
  if [ -n "$PID_SERVIDOR" ] && kill -0 "$PID_SERVIDOR" 2>/dev/null; then
    kill -INT "$PID_SERVIDOR" 2>/dev/null
    wait "$PID_SERVIDOR" 2>/dev/null
  fi
  rm -f "$LOG_SERVIDOR"
}
trap limpiar EXIT
trap 'exit 130' INT TERM

# ---------------------------------------------------------------- 1. compilar
titulo "Compilación desde cero"
if [ "$COMPILAR" -eq 1 ]; then
  ejecutar cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null || { echo "${C_ERR}falló cmake${C_0}"; exit 1; }
  ejecutar cmake --build "$BUILD" -j 2>&1 | tail -n 3
else
  nota "se omite (--sin-compilar)"
fi
for x in db_server db_client sql_lexer sql_parser sql_semantic; do
  [ -x "$BUILD/$x" ] || { echo "${C_ERR}falta $BUILD/$x: compila primero${C_0}"; exit 1; }
done
nota "ejecutables: $(cd "$BUILD" && ls db_server db_client db_populate sql_lexer sql_parser sql_semantic 2>/dev/null | tr '\n' ' ')"
pausa

# ---------------------------------------------------------------- 2. servidor
titulo "Levantar el servidor"
if (exec 3<>"/dev/tcp/127.0.0.1/$PUERTO") 2>/dev/null; then
  echo "${C_ERR}el puerto $PUERTO ya está en uso: usa --puerto con otro número${C_0}"
  exit 1
fi
echo "${C_CMD}\$ $BUILD/db_server -p $PUERTO &${C_0}"
"$BUILD/db_server" -p "$PUERTO" >"$LOG_SERVIDOR" 2>&1 &
PID_SERVIDOR=$!
for _ in $(seq 1 50); do
  grep -q "Ctrl+C para detener" "$LOG_SERVIDOR" 2>/dev/null && break
  kill -0 "$PID_SERVIDOR" 2>/dev/null || break
  sleep 0.1
done
if ! kill -0 "$PID_SERVIDOR" 2>/dev/null; then
  echo "${C_ERR}el servidor no arrancó:${C_0}"; cat "$LOG_SERVIDOR"; exit 1
fi
sed 's/^/  /' "$LOG_SERVIDOR"
LINEAS_LOG=$(wc -l <"$LOG_SERVIDOR")
pausa

# ---------------------------------------------------------------- 3. compilador
titulo "Compilador por etapas: lexer, parser LL(1) y semántico"
SQL="SELECT nombre FROM estudiantes WHERE edad >= 18;"
ejecutar "$BUILD/sql_lexer" -e "$SQL" 2>&1 | tail -n 4 | sed 's/^/  /'
nota "debe verse: Tokens: 10 (incluye EOF)"
ejecutar "$BUILD/sql_parser" -e "$SQL" 2>&1 | tail -n 2 | sed 's/^/  /'
nota "debe verse: RESULTADO: ACEPTADA (22 pasos)"
ejecutar "$BUILD/sql_semantic" -e "SELECT * FROM estudiantes WHERE edad >= 18 AND nota > 15;" 2>&1 | sed -n '/^└── Where/,$p' | sed 's/^/  /'
nota "debe verse: el AST tipado con el Cast implicito INT -> FLOAT"
pausa

# ---------------------------------------------------------------- 4. consultas
titulo "Consultas reales desde un cliente"
consulta "SELECT id, nombre, edad, nota FROM estudiantes WHERE id <= 4;"
nota "4 filas: proyección parcial"
consulta "SELECT nombre, nota FROM estudiantes WHERE nota >= 19.5 AND activo = TRUE;" 2
nota "49 filas: filtro AND sobre FLOAT y BOOLEAN"
consulta "SELECT * FROM estudiantes WHERE edad > 100;" 1
nota "0 filas, sin error"
consulta "SELECT id, estudiante_id FROM matriculas WHERE id = 4321;" 3
nota "1 fila por el índice B+ Tree"
consulta "SELECT id, estudiante_id FROM matriculas WHERE id = 4321 OR id = 0;" 1
nota "la misma fila, pero con OR el índice se descarta: SeqScan"
pausa

# ---------------------------------------------------------------- 5. errores
titulo "Errores léxico, sintáctico y semántico"
consulta "SELECT nombre @ FROM estudiantes;"
consulta "SELECT nombre FROM estudiantes WHERE;"
consulta "SELECT zzz FROM estudiantes;"
consulta "SELECT nombre FROM profesores;"
nota "cada error indica su etapa, línea y columna; el servidor sigue atendiendo"
pausa

# ---------------------------------------------------------------- 6. concurrencia
titulo "Concurrencia: 5 clientes a la vez sobre la misma tabla"
echo "${C_CMD}\$ for e in 18 19 20 21 22; do db_client -p $PUERTO -e \"SELECT id FROM estudiantes WHERE edad = \$e;\" & done; wait${C_0}"
PIDS=()
for e in 18 19 20 21 22; do
  ( r=$("$BUILD/db_client" -p "$PUERTO" -e "SELECT id FROM estudiantes WHERE edad = $e;" 2>&1 | tail -n 1)
    echo "  edad=$e -> $r" ) &
  PIDS+=($!)
done
wait "${PIDS[@]}"   # solo los clientes: un wait sin argumentos esperaría también al servidor
nota "esperado: 105, 112, 91, 101 y 104 filas (el orden de las líneas puede variar)"
pausa

# ---------------------------------------------------------------- 7. corte abrupto
titulo "Un cliente se corta a la fuerza y el servidor sigue"
echo "${C_CMD}minidb> SELECT * FROM matriculas;   (y el cliente recibe Ctrl+C)${C_0}"
( echo "SELECT * FROM matriculas;"; sleep 5 ) | "$BUILD/db_client" -p "$PUERTO" >/dev/null 2>&1 &
PID_CLIENTE=$!
sleep 0.5
kill -INT "$PID_CLIENTE" 2>/dev/null
kill -TERM "$PID_CLIENTE" 2>/dev/null
wait "$PID_CLIENTE" 2>/dev/null
sleep 0.3
nota "registro del servidor:"
tail -n +"$((LINEAS_LOG + 1))" "$LOG_SERVIDOR" | grep -E "desconect|cerrada" | tail -n 2 | sed 's/^/  /'
consulta "SELECT * FROM estudiantes WHERE id = 1500;" 4
nota "el servidor sigue respondiendo: Carlos Zegarra Ramos"
pausa

# ---------------------------------------------------------------- 8. pruebas
titulo "Pruebas automáticas"
if [ -f "$BUILD/CTestTestfile.cmake" ] && ls "$BUILD"/*_test >/dev/null 2>&1; then
  ejecutar ctest --test-dir "$BUILD" -j 2>&1 | tail -n 3 | sed 's/^/  /'
  nota "debe verse: 100% tests passed out of 296"
else
  nota "se omite: esta compilación no incluye las pruebas (GoogleTest)"
fi
pausa

# ---------------------------------------------------------------- 9. cierre
titulo "Cierre: Ctrl+C al servidor"
echo "${C_CMD}\$ kill -INT $PID_SERVIDOR   (equivale a Ctrl+C en la terminal del servidor)${C_0}"
kill -INT "$PID_SERVIDOR"
wait "$PID_SERVIDOR" 2>/dev/null
PID_SERVIDOR=""
tail -n 1 "$LOG_SERVIDOR" | sed 's/^/  /'
echo
echo "${C_OK}Demo terminada.${C_0}"
