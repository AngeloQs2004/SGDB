#!/usr/bin/env bash
# Demostracion del analizador sintactico LL(1): escenarios validos e invalidos.
# Uso: ./parser_ll1/scripts/demo_parser.sh [directorio_de_build]   (por defecto: build)
set -u
BUILD_DIR="${1:-build}"
PARSER="$BUILD_DIR/sql_parser"

if [ ! -x "$PARSER" ]; then
    echo "No se encontro $PARSER. Compila primero:" >&2
    echo "  cmake -S . -B $BUILD_DIR && cmake --build $BUILD_DIR -j" >&2
    exit 2
fi

caso() {  # caso "titulo" "sentencia" [-q]
    echo
    echo "=================================================================="
    echo "$1"
    echo "Entrada: $2"
    echo "------------------------------------------------------------------"
    if [ "${3:-}" = "-q" ]; then
        "$PARSER" -q -e "$2"
    else
        "$PARSER" -e "$2"
    fi
}

caso "1. Valida simple" \
     "SELECT * FROM estudiantes;"
caso "2. Valida compleja: varias columnas, WHERE con AND y OR" \
     "SELECT nombre, edad FROM estudiantes WHERE edad >= 18 AND nombre <> 'Ana' OR nota > 15.5;" -q
caso "3. Error: palabras clave fuera de orden" \
     "SELECT * WHERE edad > 18 FROM estudiantes;"
caso "4. Error: falta el nombre de la tabla" \
     "SELECT nombre FROM ;" -q
caso "5. Error: falta el delimitador final" \
     "SELECT nombre FROM estudiantes" -q
caso "6. Error: expresion mal formada (operador sin operando)" \
     "SELECT * FROM t WHERE edad >= ;" -q
caso "7. Error: lista de columnas con coma sobrante" \
     "SELECT nombre, FROM estudiantes;" -q
caso "8. Error lexico: no llega al parser" \
     "SELECT nombre # FROM t;" -q
echo
