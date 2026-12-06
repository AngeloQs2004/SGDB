#!/usr/bin/env bash
# Limpieza del repositorio SGDB antes de la entrega.
#
#   ./limpiar_repo.sh            -> solo MUESTRA lo que haria (no toca nada)
#   ./limpiar_repo.sh --aplicar  -> aplica los cambios con git rm / git mv
#
# Ejecutar desde la RAIZ del repositorio, con el arbol de trabajo limpio.
# Todo queda en git: si algo no te gusta, `git restore --staged . && git checkout .`
# (o `git reset --hard` antes de hacer commit) lo deja como estaba.
#
# NO mueve src/, include/ ni tests/ de la Fase 1, ni los .tex/.png de los
# informes (usan rutas relativas): eso podria romper el build o los PDFs.
set -euo pipefail

APLICAR=0
[ "${1:-}" = "--aplicar" ] && APLICAR=1

[ -f CMakeLists.txt ] && [ -d execution_engine ] && [ -d network ] \
  || { echo "Ejecuta este script desde la raiz del repositorio SGDB."; exit 2; }
git rev-parse --is-inside-work-tree >/dev/null 2>&1 \
  || { echo "Esto no es un repositorio git."; exit 2; }

if [ "$APLICAR" = "1" ] && [ -n "$(git status --porcelain)" ]; then
  echo "Hay cambios sin confirmar. Haz commit o stash antes de limpiar."
  exit 2
fi

run() {  # run <descripcion> <comando...>
  local desc="$1"; shift
  if [ "$APLICAR" = "1" ]; then
    echo "  [hecho]  $desc"
    "$@"
  else
    echo "  [plan]   $desc"
  fi
}
existe() { [ -e "$1" ]; }

echo "== 1. Codigo muerto =="
# src/main.cpp incluye minidb/database/database.hpp, que no existe en el repo;
# el CMake lo tenia comentado con un TODO.
existe src/main.cpp && run "git rm src/main.cpp" git rm -q src/main.cpp
# .gitkeep solo sirven para carpetas vacias; estas ya tienen contenido.
existe src/index/.gitkeep && run "git rm src/index/.gitkeep" git rm -q src/index/.gitkeep
existe docs/.gitkeep      && run "git rm docs/.gitkeep"      git rm -q docs/.gitkeep

echo "== 2. Bloque TODO comentado en CMakeLists.txt =="
if grep -q '^# TODO: habilitar cuando se suban' CMakeLists.txt; then
  run "borrar el bloque '# TODO ... btree_demo' de CMakeLists.txt" \
      sed -i '/^# TODO: habilitar cuando se suban/,/^# target_link_libraries(btree_demo/d' CMakeLists.txt
fi

echo "== 3. PDFs de entregas anteriores -> docs/entregas_anteriores/ =="
DEST=docs/entregas_anteriores
run "mkdir -p $DEST" mkdir -p "$DEST"
mover() {  # mover <origen> <nombre_destino>
  existe "$1" && run "git mv $1 -> $DEST/$2" git mv "$1" "$DEST/$2"
}
mover Informe_Lab4_Analizador_Lexico.pdf                     Lab4_Informe_Analizador_Lexico.pdf
mover parser_ll1/Informe_Lab5_Analizador_Sintactico.pdf      Lab5_Informe_Analizador_Sintactico.pdf
mover parser_ll1/Presentacion_Fase2.pdf                      Lab5_Presentacion_Fase2.pdf
mover semantic_analyzer/Informe_Lab6_Analizador_Semantico.pdf Lab6_Informe_Analizador_Semantico.pdf

echo "== 4. PDF duplicado (identico byte a byte al del Lab 6) =="
# Es la salida compilada de INFORME_LAB6_SEMANTICO.tex: se regenera con pdflatex.
DUP=semantic_analyzer/docs/informe/INFORME_LAB6_SEMANTICO.pdf
if existe "$DUP"; then
  run "git rm $DUP (duplicado, regenerable desde el .tex)" git rm -q "$DUP"
fi

echo "== 5. README =="
if [ -f README_nuevo.md ]; then
  run "reemplazar README.md por README_nuevo.md" bash -c 'mv -f README_nuevo.md README.md && git add README.md'
else
  echo "  (omitido: copia el README nuevo como README_nuevo.md en la raiz para reemplazarlo,"
  echo "   o simplemente sobrescribe README.md a mano)"
fi

echo
if [ "$APLICAR" = "1" ]; then
  echo "Listo. Revisa con:  git status"
  echo "Compila para verificar:  cmake -S . -B build -DMINIDB_BUILD_TESTS=OFF && cmake --build build -j"
  echo "Y confirma con:     git commit -m 'Limpieza del repositorio: codigo muerto, duplicados y README'"
else
  echo "Esto fue solo un plan. Para aplicarlo:  ./limpiar_repo.sh --aplicar"
fi
