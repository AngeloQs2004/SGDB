#!/usr/bin/env python3
"""Genera las capturas de terminal del informe de la Practica 6.

Ejecuta de verdad build/sql_semantic y convierte la salida real en LaTeX con
colores (semantic_analyzer/docs/terminales/*.tex), con el mismo estilo que las
capturas de la Practica 5.

    python3 semantic_analyzer/docs/gen_terminales.py build
"""
import os
import re
import subprocess
import sys

BUILD = sys.argv[1] if len(sys.argv) > 1 else "build"
BIN = os.path.join(BUILD, "sql_semantic")
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(HERE, "terminales")
os.makedirs(OUT, exist_ok=True)

MAX_COLS = 104  # columnas visibles por linea antes de partirla

SPECIAL = {
    "\\": r"\textbackslash{}", "{": r"\{", "}": r"\}", "#": r"\#", "$": r"\$",
    "%": r"\%", "&": r"\&", "_": r"\_", "^": r"\textasciicircum{}", "~": r"\textasciitilde{}",
    '"': r"\textquotedbl{}", " ": "~", "-": r"\char45{}",
    "<": r"\textless{}", ">": r"\textgreater{}", "'": r"\textquotesingle{}",
    "¿": r"?`", "ε": r"$\varepsilon$",
}


def tex(text):
    return "".join(SPECIAL.get(c, c) for c in text)


def color(name, text, bold=False):
    if not text:
        return ""
    body = r"\textbf{" + text + "}" if bold else text
    return r"\textcolor{%s}{%s}" % (name, body)


def c(name, raw, bold=False):
    return color(name, tex(raw), bold)


def run(args, stdin=None):
    p = subprocess.run(args, capture_output=True, text=True, input=stdin, cwd=ROOT)
    return (p.stdout + p.stderr).rstrip("\n").split("\n"), p.returncode


# ------------------------------------------------------------- coloreado
STAGE = re.compile(r"^(\[\d\] [^.]+ \.+ )(OK|ERROR)(.*)$")
DIAG = re.compile(r"^(\s*)\[(\d+):(\d+)\] (error|advertencia) (SEM-\d\d [^:]+)(: )(.*)$")
CARET = re.compile(r"^\s+\^$")
TREE = re.compile(r"^([│├└─ ]*)(\S+)(.*)$")
POS = re.compile(r"^(.*?)( \[\d+:\d+\])$")
TYPE = re.compile(r"(: )(INT|FLOAT|BOOLEAN|VARCHAR(?:\(\d+\))?|\?|<error>)")

NODE_KINDS = ("SelectStmt", "Proyeccion", "From", "Where", "TableRef", "Column", "Literal",
              "CompareExpr", "LogicalExpr", "Cast", "Star")


def colorize_tree_rest(rest):
    """Resto de una linea del AST: resolucion, tipos y posicion."""
    m = POS.match(rest)
    body, pos = (m.group(1), m.group(2)) if m else (rest, "")
    out = ""
    last = 0
    for t in TYPE.finditer(body):
        out += colorize_resolution(body[last:t.start()])
        out += c("termdim", t.group(1)) + c("termnum", t.group(2), True)
        last = t.end()
    out += colorize_resolution(body[last:])
    return out + c("termdim", pos)


def colorize_resolution(text):
    if "->" in text:
        a, b = text.split("->", 1)
        return c("termfg", a) + c("termop", "->") + c("termid", b)
    return c("termfg", text)


def colorize(line, src_lines):
    if line == "":
        return ""
    if line.startswith("RESULTADO: VALIDA"):
        return c("termgreen", line, True)
    if line.startswith("RESULTADO: RECHAZADA"):
        return c("termerr", line, True)
    if line in ("AST decorado:", "AST sin decorar:"):
        return c("termblue", line, True)
    m = STAGE.match(line)
    if m:
        ok = m.group(2) == "OK"
        return (c("termfg", m.group(1)) + c("termgreen" if ok else "termerr", m.group(2), True)
                + c("termdim", m.group(3)))
    m = DIAG.match(line)
    if m:
        sp, ln, col, sev, code, sep, msg = m.groups()
        kind = "termerr" if sev == "error" else "termwarn"
        return (tex(sp) + c("termwarn", "[%s:%s]" % (ln, col), True) + "~"
                + c(kind, sev + " " + code, True) + c("termdim", sep) + c("termfg", msg))
    if CARET.match(line):
        return tex(line[:-1]) + color("termerr", r"\makebox[0.53em]{$\boldsymbol{\wedge}$}")
    if line.strip() and line.strip() in src_lines and line.startswith("      "):
        return c("termdim", line)
    if line.startswith("  error sintactico"):
        return c("termerr", line)
    if line.startswith("  [") and "Caracter" in line:
        return c("termerr", line)
    m = TREE.match(line)
    if m and m.group(2) in NODE_KINDS:
        prefix, kind, rest = m.groups()
        return (c("termdim", prefix) + c("termkw", kind, True) + colorize_tree_rest(rest))
    if line.startswith("Catalogo") or line.startswith("TABLA"):
        return c("termblue", line, True)
    if line.startswith("  #  columna"):
        return c("termdim", line, True)
    return c("termfg", line)


def wrap(line):
    """Parte lineas muy largas; la continuacion queda sangrada."""
    if len(line) <= MAX_COLS:
        return [line]
    indent = len(line) - len(line.lstrip()) + 4
    parts = []
    while len(line) > MAX_COLS:
        cut = line.rfind(" ", 0, MAX_COLS)
        if cut <= indent:
            cut = MAX_COLS
        parts.append(line[:cut])
        line = " " * indent + line[cut:].lstrip()
    parts.append(line)
    return parts


def prompt(cmd):
    return (color("termgreen", r"angel\_db", True) + color("termdim", ":")
            + color("termblue", r"\textasciitilde", True) + color("termdim", r"\$") + "~"
            + c("termfg", cmd, True))


def render(name, blocks, size=None):
    opt = "[%s]" % size if size else ""
    parts = [r"\begin{terminal}" + opt]
    for idx, (cmd, lines) in enumerate(blocks):
        if idx:
            parts.append(r"\termgap")
        if cmd is not None:
            for k, piece in enumerate(wrap(" " * 12 + cmd)):
                piece = piece[12:] if k == 0 else piece
                parts.append(r"\termln{" + (prompt(piece) if k == 0 else c("termfg", piece, True)) + "}")
        for l in lines:
            parts.append(r"\termln{" + l + "}" if l else r"\termln{~}")
    parts.append(r"\end{terminal}")
    with open(os.path.join(OUT, name + ".tex"), "w") as f:
        f.write("\n".join(parts) + "\n")
    print("terminales/%s.tex" % name)


def semantic(sql, opts=(), short=False, stdin=False, shown=None):
    """Ejecuta sql_semantic. short=True omite las fases [1]-[3] si todo va bien."""
    if stdin:
        out, _ = run([BIN, *opts], stdin=sql)
    else:
        out, _ = run([BIN, *opts, "-e", sql])
    if shown is None:
        shown = "./build/sql_semantic %s-e \"%s\"" % ("".join(o + " " for o in opts), sql)
    if short:
        out = [l for l in out if not re.match(r"^\[[123]\] .* OK", l)]
    src = [s.strip() for s in sql.split("\n")]
    lines = []
    for l in out:
        for piece in wrap(l):
            lines.append(colorize(piece, src))
    return shown, lines


def file_block(path):
    out, _ = run(["cat", path])
    return "cat " + path, [c("termfg", l) for l in out]


# ------------------------------------------------------------- capturas
# Catalogo
out, _ = run([BIN, "-c", "semantic_analyzer/catalog/esquema.csv", "--catalogo"])
render("catalogo", [("./build/sql_semantic -c semantic_analyzer/catalog/esquema.csv --catalogo",
                     [colorize(l, []) for l in out])])

# Validas
render("valida_proyeccion", [semantic("SELECT nombre, edad FROM estudiantes;")])
render("valida_estrella", [semantic("SELECT * FROM cursos WHERE creditos >= 4.5;",
                                    ["--ast-sin-decorar"])])
render("valida_compuesta", [semantic(
    "SELECT nombre, nota FROM estudiantes WHERE edad >= 18 AND nota > 15 OR activo = TRUE;")])
render("valida_matriculas", [semantic(
    "SELECT * FROM matriculas WHERE semestre = '2026-2' AND nota_final >= 10.5 "
    "AND aprobado <> FALSE;", short=True)])

# Entidad inexistente
render("err_entidad", [
    semantic("SELECT * FROM alumnos;", short=True),
    semantic("SELECT nombre FROM estudiante;", short=True),
    semantic("SELECT nombre, creditos FROM estudiantes;", short=True),
    semantic("SELECT * FROM cursos WHERE edad > 18;", short=True),
])
render("err_multiple", [
    file_block("semantic_analyzer/consultas/invalida_multiple.sql"),
    semantic(open(os.path.join(ROOT, "semantic_analyzer/consultas/invalida_multiple.sql")).read(),
             stdin=True,
             shown="./build/sql_semantic semantic_analyzer/consultas/invalida_multiple.sql"),
])

# Tipos
render("err_tipos", [
    semantic("SELECT * FROM estudiantes WHERE edad = 'veinte';", short=True),
    semantic("SELECT * FROM estudiantes WHERE nombre > 100;", short=True),
    semantic("SELECT * FROM estudiantes WHERE activo < FALSE;", short=True),
    semantic("SELECT id FROM matriculas WHERE estudiante_id = 3000000000;", short=True),
])
multi = "SELECT * FROM estudiantes\nWHERE edad > 18 AND\n      nombre = 5 OR nota > 1;"
render("err_tipos_multilinea", [
    file_block("semantic_analyzer/consultas/invalida_tipos.sql"),
    semantic(multi, stdin=True, short=True,
             shown="./build/sql_semantic semantic_analyzer/consultas/invalida_tipos.sql"),
])

# Duplicados
render("duplicados", [
    semantic("SELECT nombre, edad, nombre FROM estudiantes;", short=True),
    semantic("SELECT nombre, edad, NOMBRE FROM estudiantes;", ["--dup=warn"], short=True),
])

# Integracion con P4 y P5
render("integracion", [
    semantic("SELECT nombre # FROM alumnos;"),
    semantic("SELECT * WHERE edad > 18 FROM alumnos;"),
])

# Estructura de la carpeta
tree = []
skip = {"terminales", "informe"}
for base, dirs, files in os.walk(os.path.join(ROOT, "semantic_analyzer")):
    dirs[:] = sorted(d for d in dirs if d not in skip)
    rel = os.path.relpath(base, ROOT)
    depth = rel.count(os.sep)
    tree.append(c("termblue", "    " * depth + os.path.basename(base) + "/", True))
    for f in sorted(files):
        tree.append(c("termfg", "    " * (depth + 1) + f))
render("arbol", [("find semantic_analyzer (sin docs/terminales ni docs/informe)", tree)],
       size=r"\fontsize{6.8}{8.2}")

# Compilacion (salida real: se fuerza el reenlace de los objetivos de la P6)
for f in ("sql_semantic", "libminidb_semantic.a"):
    try:
        os.remove(os.path.join(ROOT, BUILD, f))
    except FileNotFoundError:
        pass
out, _ = run(["cmake", "--build", BUILD, "-j"])
render("compilar", [("cmake --build build -j", [c("termfg", l) for l in out[-3:]]),
                    ("./semantic_analyzer/scripts/demo_semantic.sh build | grep -c RESULTADO",
                     [c("termfg", run(["bash", "-c", "./semantic_analyzer/scripts/demo_semantic.sh "
                                       + BUILD + " | grep -c RESULTADO"])[0][0])])])
