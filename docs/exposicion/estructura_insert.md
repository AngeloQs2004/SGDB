# Estructura de la exposición: INSERT y CREATE TABLE (5–7 min)

Guion lámina por lámina, organizado alrededor de las preguntas del docente. Cada
lámina dice qué pregunta responde, qué va en pantalla, qué visual usar, cuánto
dura y qué decir. Es solo la estructura: todavía no hay LaTeX.

**Hilo:** las preguntas → persistencia → qué cambió para insertar → el mutex →
crear tablas desde SQL → el B+ Tree al crear → demo en vivo → escala y SGBD real.

| # | Lámina | Pregunta | Tiempo | Expositor |
|---|---|---|---|---|
| 1 | Las preguntas y dónde las respondemos | todas | 0:20 | Persona 1 |
| 2 | Los datos viven en disco | ¿Es persistente? ¿Qué procede? | 0:40 | Persona 1 |
| 3 | Qué modificamos para insertar | ¿Qué modificas para insertar? | 0:50 | Persona 1 |
| 4 | Dónde va el mutex y qué pasa si dos acceden | ¿Dónde va el mutex? / Los dos quieren acceder | 1:00 | Persona 2 |
| 5 | Crear base: CREATE TABLE enlazado a SQL | Agregar crear base | 0:50 | Persona 2 |
| 6 | Al crear la tabla nace el B+ Tree vacío | ¿Hago el B+ o se crea internamente? | 0:40 | Persona 2 |
| 7 | En vivo: un cliente escribe, otro lee | (demuestra 2–6) | 1:30 | Persona 3 |
| 8 | Millones de filas, un SGBD real y lo que sigue | ¿Si hay millones? / SGBD real / ¿Qué hacer? | 0:50 | Persona 3 |

**Total: ~6:40.** Si falta tiempo, la lámina 3 baja a 30 s (solo el pipeline) y la
8 a 30 s (solo la tabla).

---

## 1 · Las preguntas y dónde las respondemos (0:20)

**Pantalla**
- Las 9 preguntas del docente en una columna, con el número de la lámina que las
  responde a la derecha.

**Visual:** lista de dos columnas (pregunta → lámina). Sin otra decoración.

**Texto hablado**
> "El docente nos dejó estas nueve preguntas. Las ordenamos para que cada lámina
> responda una o dos, y a la mitad lo mostramos funcionando en vivo."

---

## 2 · Los datos viven en disco (0:40)

**Pregunta:** ¿Tenemos persistencia? ¿Qué procede para que sea persistente?

**Pantalla**
- Cada tabla es un archivo `data/<tabla>.tbl` de páginas de 4096 bytes.
- El buffer pool trae páginas a memoria y las devuelve al disco.
- INSERT y CREATE TABLE escriben a disco **antes** de responder al cliente.
- El catálogo vive en `esquema.csv`; CREATE TABLE le agrega la tabla nueva.

**Visual:** un archivo `.tbl` como una fila de páginas (cabecera · catálogo ·
heap · heap · … · B+ Tree), y una flecha "flush" del buffer pool al disco.

**Texto hablado**
> "Sí es persistente. Cada tabla es un archivo de páginas de 4 KB. Cuando un
> cliente inserta, la página modificada se escribe al disco antes de contestarle,
> así que si se apaga el servidor la fila sigue ahí. Lo van a ver en la demo:
> reiniciamos el servidor y el registro sigue."

---

## 3 · Qué modificamos para insertar (0:50)

**Pregunta:** ¿Qué modificas para insertar?

**Pantalla**
- Pipeline: Cliente → Lexer → Parser LL(1) → Semántico → Ejecutor → Disco.
- Lexer: 5 tokens (`INSERT INTO VALUES ( )`).
- Parser: 3 reglas (R25–R27); sigue siendo LL(1).
- Semántico: cantidad de valores (SEM-09), solo literales (SEM-10), tipos
  (SEM-04), largo de VARCHAR (SEM-07).
- Ejecutor: `TableStore::Insert` en 6 pasos: lock → ¿PK libre? → heap → índice →
  contador → disco.

**Visual:** el pipeline horizontal con las capas tocadas resaltadas (reusar el
diagrama del informe); debajo, las 6 cajas de `TableStore::Insert`.

**Texto hablado**
> "Las funciones de bajo nivel ya existían: insertar en una página y en el B+ Tree.
> Lo que faltaba era que una sentencia SQL llegara hasta ellas. Agregamos tokens y
> tres reglas a la gramática, un nodo nuevo en el árbol con sus validaciones, y en
> el ejecutor una función que inserta en seis pasos. Si algo falla a la mitad, se
> deshace la fila."

---

## 4 · Dónde va el mutex y qué pasa si dos acceden (1:00)

**Preguntas:** Si quiero insertar, ¿dónde iría el mutex? Los dos quieren acceder,
¿qué procede?

**Pantalla**
- Un `shared_mutex` por tabla: SELECT lo toma **compartido**, INSERT **exclusivo**.
- Se toma antes de revisar la PK y se suelta después del flush.
- Sin él: (1) dos INSERT pisan la misma página, (2) un SELECT ve el B+ Tree a medio
  dividir, (3) *check-then-act*: dos clientes revisan la misma PK, los dos la ven
  libre y los dos insertan.
- Orden fijo esquema → tabla → buffer pool: no hay deadlock.
- Probado: 8 hilos insertan la misma PK → exactamente 1 lo logra.

**Visual:** tabla de compatibilidad 2×2:

|              | compartido | exclusivo |
|--------------|:----------:|:---------:|
| compartido   | ✔ a la vez | espera    |
| exclusivo    | espera     | espera    |

**Texto hablado**
> "El mutex va en la tabla, no en el servidor entero. Muchos SELECT pueden leer a
> la vez; un INSERT espera a que terminen y no deja entrar a nadie hasta escribir a
> disco. Lo importante es que el lock cubre desde la revisión de la clave hasta la
> escritura: si no, dos clientes podrían ver la misma clave libre y duplicarla. Lo
> probamos con ocho hilos insertando la misma clave: gana exactamente uno."

---

## 5 · Crear base: CREATE TABLE enlazado a SQL (0:50)

**Pregunta:** Agregar crear base (las funciones existían pero no estaban enlazadas).

**Pantalla**
```sql
CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, sueldo FLOAT);
```
- Gramática: R28–R36, sigue LL(1).
- Semántico: tabla existente (SEM-11), tipo o tamaño inválido (SEM-12), una sola
  PK INT o VARCHAR (SEM-13).
- Enlaza `TableHeap::CreateFirstPage`, `BPlusTree::Create` y `Catalog::CreateTable`
  (antes solo las usaba `db_populate`).
- Escribe el `.tbl`, agrega la tabla a `esquema.csv` y la deja lista sin reiniciar.
- Lock del **esquema**: exclusivo para crear; se vuelve a validar ya con el lock.
  6 clientes crean la misma tabla → 1 la crea, 5 reciben SEM-11.

**Visual:** la sentencia arriba; abajo, tres flechas a las tres funciones que se
enlazaron, y a la derecha las 4 líneas que se agregan al CSV.

**Texto hablado**
> "Esto era lo que nos dijo el docente: las funciones de creación existían pero no
> se podían llamar desde SQL. Ahora CREATE TABLE pasa por todo el compilador, el
> servidor arma el archivo con esas mismas funciones y agrega la tabla al catálogo,
> así que existe al reiniciar. Como crear una tabla cambia el catálogo que todos
> leen, tiene su propio lock, y si dos clientes crean la misma tabla, solo uno
> gana."

---

## 6 · Al crear la tabla nace el B+ Tree vacío (0:40)

**Pregunta:** Cuando creo la BD, ¿hago el B+ y qué hago? ¿O se crea el nodo
internamente?

**Pantalla**
- `BPlusTree::Create` escribe la cabecera del índice y una **hoja raíz vacía**.
- Los demás nodos los crea `BPlusTree::Insert` cuando una hoja se llena (split).
- Solo si la PK es INT; con PK VARCHAR no hay índice.

| Tabla recién creada | PK | Páginas |
|---|---|---|
| `profesores` | INT | 5: cabecera, catálogo, heap, cabecera B+, hoja raíz |
| `aulas` | VARCHAR(8) | 3: cabecera, catálogo, heap |

**Visual:** antes y después: una hoja raíz vacía → hoja llena → split en dos hojas
con un nodo interno arriba.

**Texto hablado**
> "No hay que construir el árbol a mano. Al crear la tabla nace el árbol con una
> sola hoja vacía; cada inserción agrega la clave, y cuando una hoja se llena el
> propio árbol la divide y crea el nodo de arriba. Se ve en el archivo: una tabla
> con PK entera nace con cinco páginas, una sin índice con tres."

---

## 7 · En vivo: un cliente escribe, otro lee (1:30)

**Demuestra:** láminas 2–6.

**Pantalla** (casi vacía, por si la demo falla)
```
./scripts/demo_insert.sh
```
1. Primer cliente: `INSERT INTO estudiantes VALUES (2001, 'Angel Quispe', 21, 17.5, TRUE, 'Ciencia de la Computación');`
2. Segundo cliente: `SELECT * FROM estudiantes WHERE id = 2001;`
3. Errores: PK duplicada, SEM-09, SEM-04.
4. `CREATE TABLE profesores (...)` → INSERT → `esquema.csv`.
5. Reinicio del servidor → la fila y la tabla siguen.

**Visual:** la terminal en vivo. Señalar en el log del servidor `[cliente 2]` y
`[cliente 3]`: son conexiones distintas.

**Texto hablado**
> "Esta es la prueba pedida. Un primer cliente se conecta e inserta. Se
> desconecta. Un segundo cliente, otra conexión, como se ve en el log del
> servidor, consulta y ve el registro. Ahora creamos una tabla desde SQL e
> insertamos en ella. Por último reiniciamos el servidor y todo sigue ahí."

---

## 8 · Millones de filas, un SGBD real y lo que sigue (0:50)

**Preguntas:** Si hay millones, ¿qué procede? Ver cómo lo hace un SGBD real. En
base a lo hecho, ¿qué hacer?

**Pantalla**

| Aspecto | Nuestro servidor | SGBD real | Qué haríamos |
|---|---|---|---|
| Buscar por PK | B+ Tree, O(log n) ✔ | igual | — |
| Espacio libre al insertar | recorre la cadena de páginas | mapa de espacio libre | guardar qué páginas tienen hueco |
| PK VARCHAR | barrido O(n) | índice | B+ Tree para claves de texto |
| Durabilidad | `flush` sin `fsync` | WAL + `fsync` | `fsync` al escribir |
| Escrituras a la vez | lock por tabla | lock por fila / MVCC | locks por página o fila |

**Visual:** la tabla, con la columna "Qué haríamos" en color de acento.

**Texto hablado**
> "Con millones de filas, buscar por clave sigue siendo rápido gracias al B+ Tree,
> y la tabla puede ser más grande que la memoria. Lo que no escala es buscar
> espacio libre: hoy recorremos las páginas; un SGBD real guarda un mapa de
> espacio libre, y eso es lo primero que haríamos. Después, fsync para sobrevivir a
> un corte de luz, índice para claves de texto y locks más finos."

**Cierre (una línea):** "341 pruebas automáticas pasan, ThreadSanitizer no
reporta carreras, y la prueba de los dos clientes también está automatizada."

---

## Apéndice (no se proyecta salvo pregunta)

**A · Preguntas probables, con respuesta en una línea**
- *¿Por qué no basta el mutex del buffer pool?* Protege una página a la vez; un
  INSERT toca heap, índice y contador, y además revisa la PK antes: necesita un lock
  que cubra todo eso junto.
- *¿Por qué escribir a disco en cada INSERT?* Para que lo confirmado al cliente
  sobreviva a un reinicio; un SGBD real lo abarata con WAL.
- *¿Por qué no hay deadlock?* Todos toman los locks en el mismo orden: esquema →
  tabla → buffer pool.
- *¿Por qué CREATE TABLE vuelve a analizar la sentencia?* Entre soltar el lock
  compartido y tomar el exclusivo, otro cliente pudo crear la misma tabla.
- *¿Por qué `cursos` revisa la PK con un barrido?* Su PK es VARCHAR y el B+ Tree
  solo indexa enteros.

**B · Salida de la demo:** captura completa de `./scripts/demo_insert.sh --sin-pausa`
como respaldo.

**C · Celdas nuevas de la tabla M:** `M[<Query>, INSERT] = 25`,
`M[<Query>, CREATE] = 28`, `M[<ValRest>, ,] = 26`, `M[<ValRest>, )] = 27`,
`M[<ColDef>, id] = 31`, etc. (lista completa en `parser_ll1/docs/GRAMATICA.md`).

## Antes de exponer

- Correr `./scripts/demo_insert.sh --sin-pausa` en la máquina de la exposición
  (`build/` compilado, puerto 5435 libre).
- Ensayar con cronómetro: el total debe quedar entre 5 y 7 minutos.
- Confirmar la cifra de la lámina 8 con una corrida fresca de `ctest --test-dir build`.
