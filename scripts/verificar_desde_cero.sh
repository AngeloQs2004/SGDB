#!/usr/bin/env bash
# Compila el proyecto DESDE CERO y ejecuta la prueba de concurrencia con procesos
# reales. Es lo mismo que haras en vivo en la exposicion.
#
# Uso (desde la raiz del repositorio):  ./scripts/verificar_desde_cero.sh [puerto]
#   Con GoogleTest instalado tambien corre ctest; sin el, lo omite.
set -euo pipefail

PUERTO="${1:-5599}"
BUILD=build_verificacion

[ -f CMakeLists.txt ] && [ -d network ] \
  || { echo "Ejecuta este script desde la raiz del repositorio."; exit 2; }

echo "== 1. Compilacion desde cero ($BUILD) =="
rm -rf "$BUILD"
TESTS=OFF
if [ -f /usr/include/gtest/gtest.h ] || [ -d /usr/local/include/gtest ]; then TESTS=ON; fi
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DMINIDB_BUILD_TESTS="$TESTS" > /dev/null
cmake --build "$BUILD" -j"$(nproc 2>/dev/null || echo 4)" 2>&1 | grep -E "error|warning: unused|Built target db_(server|client)" || true

for exe in db_server db_client db_populate; do
  [ -x "$BUILD/$exe" ] || { echo "FALLO: no se genero $BUILD/$exe"; exit 1; }
done
echo "  ejecutables generados: db_server db_client db_populate"

echo "== 2. Datos (>= 1000 registros por tabla) =="
"$BUILD/db_populate" --force | tail -5

if [ "$TESTS" = "ON" ]; then
  echo "== 3. Pruebas unitarias (ctest) =="
  ctest --test-dir "$BUILD" --output-on-failure -j"$(nproc 2>/dev/null || echo 4)" | tail -8
else
  echo "== 3. Pruebas unitarias: omitidas (GoogleTest no instalado) =="
fi

echo "== 4. Concurrencia con procesos reales =="
bash scripts/run_concurrency_demo.sh "$BUILD" "$PUERTO"

echo
echo "TODO CORRECTO. Para la demo manual:"
echo "  $BUILD/db_server -p 5432           # terminal 1"
echo "  $BUILD/db_client -p 5432           # terminales 2..6"
