# Product

<!-- impeccable:product-schema 1 -->

> Registro inferido del enunciado (`EDA_Trab.Final.pdf`), del README y del informe final.
> El usuario pidió no ser consultado; los puntos marcados *(inferido)* no fueron confirmados.

## Platform

web

(La superficie actual es una presentación Beamer en PDF 16:9 proyectada en aula; no hay UI web.)

## Users
- **Docentes evaluadores** de Estructuras de Datos Avanzadas (UNSA, Escuela de Ciencia de la
  Computación): califican la exposición del Trabajo Final con la rúbrica de 20 pts y hacen preguntas
  técnicas individuales.
- **El equipo expositor** (3 integrantes) usa las láminas como guion de la sustentación y de la demo en vivo.
- **Compañeros de clase** presentes en el aula *(inferido)*.

## Product Purpose
SGDB es un servidor de base de datos relacional de solo lectura (`SELECT`) en C++20 que integra un
compilador de consultas (lexer, parser LL(1), analizador semántico con AST tipado) con un motor de
almacenamiento en disco (páginas, buffer pool LRU, B+ Tree) y lo expone a varios clientes TCP
concurrentes, un hilo por cliente. La exposición tiene éxito si el docente comprueba cada uno de los
6 entregables del enunciado §5 contra su criterio de aceptación y la demo corre sin fallos.

## Positioning
La consulta viaja entera por un pipeline propio por hilo
(Cliente → Lexer → Parser → Semántico → Ejecutor en disco → Respuesta) sin optimizador: el ejecutor
interpreta directamente el AST decorado sobre los archivos reales de la Fase 1, con sincronización
en tres niveles (shared_mutex por tabla, mutex del pool, pin count).

## Operating Context
- Exposición oral grupal el viernes 11/dic/2026 en aula, con proyector *(inferido: luz diurna o fluorescente)*.
- Durante la sesión el equipo compila desde cero, levanta `db_server` y varios `db_client` y ejecuta consultas en vivo.
- Rúbrica: Disco y Thread-Safety 4 · Motor/AST 4 · Servidor TCP y Pruebas 5 · Informe y Repo 3 · Exposición y Demo 4.

## Capabilities and Constraints
- SQL: `SELECT (* | cols) FROM tabla [WHERE cond];` con `= <> < > <= >=`, `AND`/`OR` (AND > OR), tipos INT, FLOAT, VARCHAR(n), BOOLEAN, promoción INT→FLOAT.
- Sin JOIN, paréntesis, NULL, agregados ni ORDER BY; índice solo para igualdad sobre PK INT; resultado armado en memoria.
- Protocolo con prefijo de longitud (4 B big endian), respuestas OK / ERROR por etapa.

## Evidence on Hand
- Capturas reales: `docs/informe_final/ev_q1.txt` … `ev_q7.txt`, `ev_demo.txt`, `ev_server.txt`.
- Cifras del informe: 3 tablas (2 000 / 1 000 / 5 000 registros), 296 pruebas automáticas + 12 chequeos con procesos reales, 0 reportes bajo TSan y ASan/UBSan, 131 conexiones atendidas = 131 liberadas.
- Escudo institucional: `docs/informe_final/Escudo_UNSA.png`.
- No hay benchmarks de rendimiento ni comparativas con otros motores: no inventarlos.

## Product Principles
1. Cada afirmación remite a evidencia del repo (prueba, captura, archivo).
2. Los entregables del enunciado son la estructura; la rúbrica es la vara.
3. Honestidad sobre las limitaciones.
4. Que se entienda a distancia: el docente lee desde el fondo del aula *(inferido)*.

## Accessibility & Inclusion
Proyección en aula: contraste alto y texto legible a 4–8 m *(inferido)*.
