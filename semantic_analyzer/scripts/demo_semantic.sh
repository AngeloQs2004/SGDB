#!/usr/bin/env bash
# Demostracion del analizador semantico (Practica 6): escenarios de la seccion 6.
# Uso: ./semantic_analyzer/scripts/demo_semantic.sh [directorio_de_build]   (por defecto: build)
set -u
BUILD_DIR="${1:-build}"
BIN="$BUILD_DIR/sql_semantic"
CATALOGO="$(dirname "$0")/../catalog/esquema.csv"

if [ ! -x "$BIN" ]; then
    echo "No se encontro $BIN. Compila primero:" >&2
    echo "  cmake -S . -B $BUILD_DIR && cmake --build $BUILD_DIR -j" >&2
    exit 2
fi

caso() {  # caso "titulo" "sentencia" [opciones extra]
    local titulo="$1" sql="$2"; shift 2
    echo
    echo "=================================================================="
    echo "$titulo"
    echo "Entrada: $sql"
    echo "------------------------------------------------------------------"
    "$BIN" -c "$CATALOGO" "$@" -e "$sql"
    echo "(codigo de salida: $?)"
}

echo "################ CATALOGO (TABLA DE SIMBOLOS) ################"
"$BIN" -c "$CATALOGO" --catalogo

echo
echo "################ 1. CONSULTAS SEMANTICAMENTE VALIDAS ################"
caso "1.1 Proyeccion especifica" \
     "SELECT nombre, edad FROM estudiantes;"
caso "1.2 Expansion de SELECT *" \
     "SELECT * FROM cursos;"
caso "1.3 WHERE compuesto (AND/OR, promocion INT->FLOAT, BOOLEAN)" \
     "SELECT nombre, nota FROM estudiantes WHERE edad >= 18 AND nota > 15 OR activo = TRUE;"
caso "1.4 SELECT * con WHERE sobre VARCHAR, FLOAT y BOOLEAN" \
     "SELECT * FROM matriculas WHERE semestre = '2026-2' AND nota_final >= 10.5 AND aprobado <> FALSE;"
caso "1.5 AST antes y despues del analisis" \
     "SELECT * FROM cursos WHERE creditos >= 4.5;" --ast-sin-decorar

echo
echo "################ 2. ERRORES DE ENTIDAD INEXISTENTE ################"
caso "2.1 Tabla no registrada en el catalogo" \
     "SELECT * FROM alumnos;"
caso "2.2 Tabla mal escrita (sugerencia)" \
     "SELECT nombre FROM estudiante;"
caso "2.3 Columna que no pertenece a la tabla del FROM (SELECT)" \
     "SELECT nombre, creditos FROM estudiantes;"
caso "2.4 Columna inexistente en WHERE" \
     "SELECT * FROM cursos WHERE edad > 18;"
caso "2.5 Varios errores en una sola pasada" \
     "SELECT nombres, edad FROM estudiantes WHERE nota_final > 10;"

echo
echo "################ 3. ERRORES DE INCOMPATIBILIDAD DE TIPOS ################"
caso "3.1 INT comparado con VARCHAR" \
     "SELECT * FROM estudiantes WHERE edad = 'veinte';"
caso "3.2 VARCHAR comparado con INT" \
     "SELECT * FROM estudiantes WHERE nombre > 100;"
caso "3.3 BOOLEAN con operador de orden" \
     "SELECT * FROM estudiantes WHERE activo < FALSE;"
caso "3.4 Error dentro de una condicion compuesta (multilinea)" \
     "SELECT * FROM estudiantes
WHERE edad > 18 AND
      nombre = 5 OR nota > 1;"
caso "3.5 Literal fuera del rango de INT" \
     "SELECT id FROM matriculas WHERE estudiante_id = 3000000000;"

echo
echo "################ 4. COLUMNAS DUPLICADAS ################"
caso "4.1 Politica por defecto: rechazar" \
     "SELECT nombre, edad, nombre FROM estudiantes;"
caso "4.2 Politica --dup=warn: advertir" \
     "SELECT nombre, edad, NOMBRE FROM estudiantes;" --dup=warn

echo
echo "################ 5. INTEGRACION CON P4 Y P5 ################"
caso "5.1 Error lexico: no se ejecuta el analisis semantico" \
     "SELECT nombre # FROM alumnos;"
caso "5.2 Error sintactico: no se ejecuta el analisis semantico" \
     "SELECT * WHERE edad > 18 FROM alumnos;"
echo
