#!/usr/bin/env bash
# Prueba de concurrencia con procesos reales: levanta db_server y lanza varios
# db_client en paralelo contra la misma tabla; verifica que cada uno recibe
# exactamente SU resultado, que una consulta invalida no afecta a los demas, y que
# matar a un cliente con Ctrl+C (SIGINT) a mitad de ejecucion no tumba al servidor.
#
# Uso: scripts/run_concurrency_demo.sh [directorio_de_binarios] [puerto]
#   (ejecutar desde la raiz del repositorio; requiere data/*.tbl: ./db_populate)
set -u
BIN=${1:-build}
PORT=${2:-5599}
SERVER=$BIN/db_server
CLIENT=$BIN/db_client
OUT=$(mktemp -d)
trap 'kill $SERVER_PID 2>/dev/null; rm -rf "$OUT"' EXIT

[ -x "$SERVER" ] && [ -x "$CLIENT" ] || { echo "no encuentro db_server/db_client en $BIN"; exit 2; }
[ -f data/estudiantes.tbl ] || { echo "faltan los datos: ejecute $BIN/db_populate primero"; exit 2; }

"$SERVER" -p "$PORT" > "$OUT/server.log" 2>&1 &
SERVER_PID=$!
for _ in $(seq 50); do grep -q "escuchando" "$OUT/server.log" && break; sleep 0.1; done
grep -q "escuchando" "$OUT/server.log" || { echo "el servidor no arranco"; cat "$OUT/server.log"; exit 1; }

FAIL=0
check() { if [ "$2" = "1" ]; then echo "  [OK]    $1"; else echo "  [FALLO] $1"; FAIL=1; fi; }
q() { "$CLIENT" -p "$PORT" "$@"; }

echo "== 1. Referencia: cada consulta ejecutada sola =="
QUERIES=(
  "SELECT id, nombre, edad FROM estudiantes WHERE edad = 20 AND activo = TRUE;"
  "SELECT id, nota FROM estudiantes WHERE nota >= 18.5;"
  "SELECT codigo, nombre FROM cursos WHERE creditos = 4 OR obligatorio = TRUE;"
  "SELECT id, estudiante_id FROM matriculas WHERE aprobado = TRUE AND semestre = '2025-1';"
  "SELECT * FROM estudiantes WHERE carrera = 'Medicina' AND edad < 25;"
  "SELECT id, nombre FROM estudiantes WHERE edad > 200;"
)
# El tiempo cambia en cada ejecucion: se compara solo la tabla (sin la linea de tiempos).
strip() { grep -v "ejecución:"; }
for i in "${!QUERIES[@]}"; do q -e "${QUERIES[$i]}" | strip > "$OUT/ref_$i.txt"; done

echo "== 2. ${#QUERIES[@]} clientes simultaneos, 20 rondas cada uno =="
PIDS=()
for i in "${!QUERIES[@]}"; do
  (
    ok=1
    for round in $(seq 20); do
      q -e "${QUERIES[$i]}" | strip > "$OUT/run_${i}_$round.txt"
      cmp -s "$OUT/ref_$i.txt" "$OUT/run_${i}_$round.txt" || ok=0
    done
    echo $ok > "$OUT/result_$i"
  ) &
  PIDS+=($!)
done
wait "${PIDS[@]}"
for i in "${!QUERIES[@]}"; do check "cliente $i recibio solo su resultado" "$(cat "$OUT/result_$i")"; done

echo "== 3. Errores en una sesion mientras otras trabajan =="
printf '%s\n' "SELEC x;" "SELECT zzz FROM estudiantes;" "SELECT 'abc FROM x;" "SELECT id FROM estudiantes WHERE id = 5;" \
  | q > "$OUT/errors.txt" 2>&1
check "error sintactico informado"  "$(grep -q 'ERROR SINTACTICO' "$OUT/errors.txt" && echo 1 || echo 0)"
check "error semantico informado"   "$(grep -q 'ERROR SEMANTICO' "$OUT/errors.txt" && echo 1 || echo 0)"
check "error lexico informado"      "$(grep -q 'ERROR LEXICO' "$OUT/errors.txt" && echo 1 || echo 0)"
check "la sesion siguio y respondio la consulta valida" "$(grep -q '(1 fila)' "$OUT/errors.txt" && echo 1 || echo 0)"

echo "== 4. Cierre forzado de clientes a mitad de una consulta pesada =="
# En una terminal, Ctrl+C envia SIGINT y mata a db_client (no instala manejador).
# Un script no interactivo hereda SIGINT ignorado en los procesos de fondo, por eso
# aqui se usa SIGKILL, que es la muerte abrupta mas dura: el sistema operativo cierra
# el socket sin que el cliente diga nada.
( for _ in $(seq 500); do echo "SELECT * FROM matriculas;"; done ) > "$OUT/heavy.sql"
VICTIMS=()
for _ in 1 2 3; do
  "$CLIENT" -p "$PORT" -f "$OUT/heavy.sql" > /dev/null 2>&1 &
  VICTIMS+=($!)
done
sleep 0.3
kill -KILL "${VICTIMS[@]}" 2>/dev/null
wait "${VICTIMS[@]}" 2>/dev/null
check "el servidor sigue vivo tras morir 3 clientes" "$(kill -0 $SERVER_PID 2>/dev/null && echo 1 || echo 0)"
q -e "SELECT id FROM estudiantes WHERE id = 99;" | grep -q "(1 fila)" && R=1 || R=0
check "y atiende a un cliente nuevo" "$R"

sleep 0.6
echo "== 5. Registro del servidor =="
grep -c "conectado desde" "$OUT/server.log" | sed 's/^/  conexiones atendidas: /'
grep -cE "se desconectó|desconexión abrupta|no se pudo responder" "$OUT/server.log" | sed 's/^/  desconexiones detectadas y recursos liberados: /'

kill -INT $SERVER_PID 2>/dev/null; wait $SERVER_PID 2>/dev/null
tail -1 "$OUT/server.log" | sed 's/^/  /'
[ $FAIL -eq 0 ] && echo "TODAS LAS PRUEBAS PASARON" || echo "HAY FALLOS"
exit $FAIL
