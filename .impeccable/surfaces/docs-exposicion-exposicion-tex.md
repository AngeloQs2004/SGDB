---
version: 1
slug: "docs-exposicion-exposicion-tex"
primary_target: "docs/exposicion/exposicion.tex"
related_targets: []
---

## Scope
Presentación Beamer 16:9 (PDF) de la exposición final del SGDB ante los docentes de EDA. Modo: Read. Construcción en código (LaTeX/TikZ).

## Audience, job, constraints
Docentes evaluadores con la rúbrica de 20 pts; el equipo usa las láminas como guion. Aula con proyector y luz diurna: fondo claro, contraste alto, texto legible a 4–8 m. Estructura = los 6 entregables del §5; vara = rúbrica §8.

## Direction contract
THESIS: Un motor de base de datos se presenta como lo que es: un fichero de registros. Cada lámina es una ficha catalográfica con su signatura, cada entregable es una guía de cartulina con pestaña, y la rúbrica va en el portaetiquetas de latón del cajón. Se rechaza el deck académico de barra azul con viñetas y la “terminal negra con neón”.
OWN-WORLD: Ficha blanca, tinta azul-negra de cinta, filete rojo bajo el título, renglones azul pálido solo en tablas, guías de cartulina prensada (seis tonos mate: buey, pizarra, bosque, ocre, ciruela, bermellón), latón para el portaetiquetas, sello violeta de “VERIFICADO”. Gill Sans (Gillius ADF) para títulos y etiquetas, máquina de escribir (TeX Gyre Cursor) solo para signaturas, Source Code Pro para el código.
STORY: El docente entiende qué entregable se está demostrando, con qué criterio y cuántos puntos; ve el pipeline de la consulta y la evidencia del repo; termina cotejando cada criterio de aceptación con su prueba y viendo la demo.
FIRST VIEWPORT: La portada es la ficha catalográfica del propio trabajo, grande, sobre el fondo de cartulina de un cajón: signatura arriba a la izquierda, autores como asiento principal, título y subtítulo en el cuerpo, pie de imprenta (Arequipa: UNSA, 2026), descripción física, notas y pistas con los docentes; orificio de la varilla abajo al centro; escudo pequeño en el ángulo superior derecho.
FORM: candidato 7 de 7 de la lista propia (fichero de biblioteca); seed:3ed1405107f715bb. Mejoras tomadas de los retadores descartados: (emission-line rail) el estado se marca con la forma de la línea y no con el tono: pestaña activa rellena, inactivas solo con filete; (Saville catalog) numeración estricta de catálogo, cada lámina con su signatura y la lámina índice como único mapa; (Shibuya obi) choque de densidad en las guías: cara casi vacía con un numeral grande frente a una franja densa de metadatos.
FINISH: unreviewed and undocumented is unfinished; this build ends with the finish review, the verdict, DESIGN.md, and every shipping raster carrying its provenance

## Memorable moment
La portada como ficha catalográfica y el sello violeta “VERIFICADO” en cada lámina de criterio de aceptación.
