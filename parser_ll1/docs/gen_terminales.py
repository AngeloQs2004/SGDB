#!/usr/bin/env python3
"""Genera las capturas de terminal del informe y de las diapositivas.

Ejecuta de verdad sql_lexer, sql_parser, parser_test y ctest y convierte la
salida real en LaTeX con colores (terminales/*.tex). Tambien genera los datos
de la animacion de la pila para las diapositivas (terminales/pila_*.tex).

    python3 parser_ll1/docs/gen_terminales.py build
"""
import os
import re
import subprocess
import sys

BUILD = sys.argv[1] if len(sys.argv) > 1 else "build"
SQL_LEXER = os.path.join(BUILD, "sql_lexer")
SQL_PARSER = os.path.join(BUILD, "sql_parser")
PARSER_TEST = os.path.join(BUILD, "parser_test")
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "terminales")
os.makedirs(OUT, exist_ok=True)

SPECIAL = {
    "\\": r"\textbackslash{}", "{": r"\{", "}": r"\}", "#": r"\#", "$": r"\$",
    "%": r"\%", "&": r"\&", "_": r"\_", "^": r"\^{}", "~": r"\textasciitilde{}",
    '"': r"\textquotedbl{}", " ": "~", "-": r"\char45{}",
    "<": r"\textless{}", ">": r"\textgreater{}", "'": r"\textquotesingle{}",
    "ε": r"$\varepsilon$",
}


def tex(text):
    return "".join(SPECIAL.get(c, c) for c in text)


def color(name, text, bold=False):
    if not text:
        return ""
    body = r"\textbf{" + text + "}" if bold else text
    return r"\textcolor{%s}{%s}" % (name, body)


def run(args, cwd=None):
    p = subprocess.run(args, capture_output=True, text=True, cwd=cwd)
    return (p.stdout + p.stderr).rstrip("\n").split("\n"), p.returncode


# ------------------------------------------------------------------ lexer
def token_color(kind):
    if kind.startswith("KEYWORD_"):
        return "termkw"
    if kind == "IDENTIFIER":
        return "termid"
    if kind == "STRING_LITERAL":
        return "termstr"
    if kind in ("INTEGER_LITERAL", "DECIMAL_LITERAL"):
        return "termnum"
    if kind in ("COMMA", "SEMICOLON", "ASTERISK"):
        return "termpunct"
    if kind == "EOF":
        return "termdim"
    return "termop"


ROW = re.compile(r"^(\s*)(\d+)(\s+)(\d+)(\s+)(\S+)(\s+)(.*)$")
LEXERR = re.compile(r"^(\s*)\[(\d+):(\d+)\](\s+)(.*)$")


def colorize_lexer(line):
    if line.startswith(" LINEA"):
        return color("termdim", tex(line), True)
    if line.startswith("----") or line.startswith("Tokens:"):
        return color("termdim", tex(line))
    m = ROW.match(line)
    if m:
        sp, ln, s1, col, s2, kind, s3, lexeme = m.groups()
        return (tex(sp) + color("termdim", tex(ln)) + tex(s1) + color("termdim", tex(col))
                + tex(s2) + color(token_color(kind), tex(kind), True) + tex(s3)
                + color("termfg", tex(lexeme)))
    return colorize_common(line)


# ------------------------------------------------------------------ parser
TERMINALS_KW = {"SELECT", "FROM", "WHERE", "AND", "OR"}


def colorize_symbol(word):
    if word.startswith("<") and word.endswith(">") and len(word) > 2:
        return color("termkw", tex(word))
    if word == "$":
        return color("termdim", tex(word))
    if word in TERMINALS_KW:
        return color("termblue", tex(word), True)
    if word in ("id", "int", "dec", "str"):
        return color("termid", tex(word))
    return color("termop", tex(word))


def colorize_cell(cell, fn):
    return "".join(tex(p) if p.isspace() else fn(p) for p in re.split(r"(\s+)", cell) if p)


def colorize_action(cell):
    m = re.match(r"^(R\d+:)(.*)$", cell)
    if m:
        return color("termwarn", tex(m.group(1)), True) + colorize_cell(m.group(2), colorize_symbol_or_arrow)
    if cell.startswith("match"):
        return color("termgreen", tex(cell))
    if cell.startswith("aceptar"):
        return color("termgreen", tex(cell), True)
    if cell.startswith("error"):
        return color("termerr", tex(cell), True)
    return color("termfg", tex(cell))


def colorize_symbol_or_arrow(word):
    if word == "->":
        return color("termdim", r"$\rightarrow$")
    if word == "ε":
        return color("termdim", r"$\varepsilon$")
    return colorize_symbol(word)


def colorize_common(line):
    if line.startswith("RESULTADO: ACEPTADA"):
        return color("termgreen", tex(line), True)
    if line.startswith("RESULTADO: RECHAZADA"):
        return color("termerr", tex(line), True)
    m = re.match(r"^(error sintactico en )(linea \d+, columna \d+)(: )(.*)$", line)
    if m:
        return (color("termerr", tex(m.group(1)), True) + color("termwarn", tex(m.group(2)), True)
                + color("termerr", tex(m.group(3))) + color("termfg", tex(m.group(4))))
    if line.startswith("Errores lexicos"):
        return color("termerr", tex(line), True)
    m = LEXERR.match(line)
    if m:
        sp, ln, col, sp2, msg = m.groups()
        return (tex(sp) + color("termwarn", tex("[%s:%s]" % (ln, col))) + tex(sp2)
                + color("termerr", tex(msg)))
    return color("termfg", tex(line))


def colorize_parser(line):
    if line.startswith("PASO"):
        return color("termdim", tex(line), True)
    if line.startswith("----"):
        return color("termdim", tex(line))
    parts = line.split(" | ")
    if len(parts) == 4 and parts[0].strip().isdigit():
        sep = color("termdim", tex(" | "))
        return (color("termdim", tex(parts[0])) + sep
                + colorize_cell(parts[1], colorize_symbol) + sep
                + colorize_cell(parts[2], colorize_symbol) + sep
                + colorize_action(parts[3]))
    return colorize_common(line)


# ------------------------------------------------------------------ pruebas
GT = re.compile(r"^(\[\s*(?:OK|RUN|PASSED|FAILED)\s*\]|\[=+\]|\[-+\])(.*)$")


def colorize_tests(line):
    if "tests passed" in line:
        return color("termgreen", tex(line), True)
    m = GT.match(line)
    if m:
        tag, rest = m.groups()
        c = "termerr" if "FAILED" in tag else "termgreen"
        return color(c, tex(tag)) + color("termfg", tex(rest))
    if re.match(r"^\s*\d+/\d+ Test", line):
        m = re.match(r"^(.*?)(Passed|\*\*\*Failed)(.*)$", line)
        if m:
            c = "termgreen" if m.group(2) == "Passed" else "termerr"
            return color("termdim", tex(m.group(1))) + color(c, tex(m.group(2)), True) + color("termdim", tex(m.group(3)))
    if line.startswith("[100%]") or line.startswith("[ "):
        return color("termgreen", tex(line))
    return color("termdim", tex(line))


# ------------------------------------------------------------------ salida
def prompt(cmd):
    return (color("termgreen", r"angel\_db", True) + color("termdim", ":")
            + color("termblue", r"\textasciitilde", True) + color("termdim", r"\$") + "~"
            + color("termfg", tex(cmd), True))


def render(name, blocks, size=None):
    """blocks: lista de (comando, lineas_ya_coloreadas)."""
    width = max([len(cmd) + 13 for cmd, _ in blocks] + [0])
    opt = "[%s]" % size if size else ""
    parts = [r"\begin{terminal}" + opt]
    for idx, (cmd, lines) in enumerate(blocks):
        if idx:
            parts.append(r"\termgap")
        if cmd is not None:
            parts.append(r"\termln{" + prompt(cmd) + "}")
        for l in lines:
            parts.append(r"\termln{" + l + "}" if l else r"\termln{~}")
    parts.append(r"\end{terminal}")
    with open(os.path.join(OUT, name + ".tex"), "w") as f:
        f.write("\n".join(parts) + "\n")
    print("terminales/%s.tex" % name)


def lexer_block(sql):
    out, _ = run([SQL_LEXER, "-e", sql])
    return ('./build/sql_lexer -e "%s"' % sql, [colorize_lexer(l) for l in out])


def parser_block(sql, quiet=False):
    args = [SQL_PARSER] + (["-q"] if quiet else []) + ["-e", sql]
    out, code = run(args)
    shown = './build/sql_parser %s-e "%s"' % ("-q " if quiet else "", sql)
    return (shown, [colorize_parser(l) for l in out]), out


SMALL = r"\fontsize{5.2}{6.7}"
MEDIUM = r"\fontsize{7}{9}"

# Informe ------------------------------------------------------------------
render("lexer_valida", [lexer_block("SELECT nombre, edad FROM estudiantes WHERE edad >= 18;")])

block, _ = parser_block("SELECT * FROM t WHERE a = 1;")
render("parser_valida", [block], SMALL)

errores = [
    "SELECT * WHERE edad > 18 FROM estudiantes;",
    "SELECT nombre FROM ;",
    "SELECT nombre FROM estudiantes",
    "SELECT * FROM t WHERE edad >= ;",
    "SELECT nombre, FROM estudiantes;",
]
render("parser_errores", [parser_block(q, quiet=True)[0] for q in errores])

block, _ = parser_block("SELECT * WHERE edad > 18 FROM estudiantes;")
render("parser_error_traza", [block], SMALL)

render("parser_lexico", [parser_block("SELECT nombre # FROM t;", quiet=True)[0]])

gt, _ = run([PARSER_TEST, "--gtest_brief=1"])
gt = [l for l in gt if not l.startswith("Running main()")]
ct, _ = run(["ctest", "--test-dir", BUILD, "-R", "Lexer|Parser|Grammar|ParseTable"])
ct_tail = [l for l in ct if l.strip()][-3:]
render("pruebas", [("./build/parser_test --gtest_brief=1", [colorize_tests(l) for l in gt]),
                   ('ctest --test-dir build -R "Lexer|Parser|Grammar|ParseTable"',
                    [colorize_tests(l) for l in ct_tail])], MEDIUM)

bt, _ = run(["cmake", "--build", BUILD, "--target", "sql_parser", "parser_test"])
render("compilar", [("cmake -S . -B build && cmake --build build -j",
                     [colorize_tests(l) for l in bt if "Built target" in l])])

# Diapositivas -------------------------------------------------------------
SLIDE = r"\fontsize{6.6}{8.2}"
render("slide_lexer", [lexer_block("SELECT nombre FROM t WHERE edad >= 18;")], SLIDE)
render("slide_errores", [parser_block(q, quiet=True)[0] for q in errores[:3]], SLIDE)
render("slide_pruebas", [("./build/parser_test --gtest_brief=1", [colorize_tests(l) for l in gt]),
                         ('ctest --test-dir build -R "Lexer|Parser"',
                          [colorize_tests(l) for l in ct_tail if "tests passed" in l])], SLIDE)


block, _ = parser_block("SELECT * FROM t;")
render("slide_traza", [block], r"\fontsize{6.2}{7.8}")


render("comandos", [(c, []) for c in [
    "cmake -S . -B build && cmake --build build -j",
    './build/sql_parser -e "SELECT nombre FROM estudiantes WHERE edad >= 18;"',
    './build/sql_parser -q -e "SELECT nombre FROM ;"',
    "./parser_ll1/scripts/demo_parser.sh",
    'ctest --test-dir build -R "Lexer|Parser|Grammar|ParseTable"',
]])


# Informe de la Practica 5 -------------------------------------------------
def tex_cell(text):
    out = []
    for c in text.replace("->", "\x00"):
        if c == "\x00":
            out.append(r"$\rightarrow$")
            continue
        if c == "ε":
            out.append(r"$\varepsilon$")
        else:
            out.append(SPECIAL.get(c, c) if c != " " else " ")
    return "".join(out).replace(r"\textless{}", "<").replace(r"\textgreater{}", ">")


def tabla_traza(name, sql):
    """Traza completa como longtable (Paso | Pila | Entrada | Accion)."""
    _, out = parser_block(sql)
    rows = []
    for line in out:
        parts = line.split(" | ")
        if len(parts) == 4 and parts[0].strip().isdigit():
            p = [x.strip() for x in parts]
            action = tex_cell(p[3])
            if p[3].startswith("match"):
                action = r"\textcolor{ok}{" + action + "}"
            elif p[3].startswith("aceptar"):
                action = r"\textcolor{ok}{\textbf{" + action + "}}"
            elif p[3].startswith("error"):
                action = r"\textcolor{bad}{\textbf{" + action + "}}"
            rows.append("%s & \\texttt{%s} & \\texttt{%s} & \\texttt{%s} \\\\" %
                        (p[0], tex_cell(p[1]), tex_cell(p[2]), action))
    head = (r"{\scriptsize" "\n" r"\setlength{\tabcolsep}{3pt}" "\n"
            r"\begin{longtable}{@{}r>{\raggedright}p{4.9cm}>{\raggedright}p{4.1cm}>{\raggedright\arraybackslash}p{5.6cm}@{}}"
            "\n" r"\toprule" "\n" r"\textbf{Paso} & \textbf{Pila (fondo $\rightarrow$ tope)} & \textbf{Entrada restante} & \textbf{Acción}\\"
            "\n" r"\midrule" "\n" r"\endhead" "\n")
    with open(os.path.join(OUT, name + ".tex"), "w") as f:
        f.write(head + "\n".join(rows) + "\n" r"\bottomrule" "\n" r"\end{longtable}" "\n}\n")
    print("terminales/%s.tex (%d pasos)" % (name, len(rows)))


tabla_traza("tabla_traza_valida", "SELECT nombre, edad FROM estudiantes WHERE edad >= 18;")
tabla_traza("tabla_traza_compleja", "SELECT a, b FROM t WHERE a > 1 AND b = 'x' OR c <= 2.5;")
tabla_traza("tabla_traza_error", "SELECT * WHERE edad > 18 FROM estudiantes;")

render("inf_validas_simples", [parser_block(q, quiet=True)[0] for q in [
    "SELECT * FROM estudiantes;",
    "SELECT nombre FROM estudiantes;",
    "SELECT * FROM estudiantes WHERE edad >= 18;"]])
render("inf_validas_complejas", [parser_block(q, quiet=True)[0] for q in [
    "SELECT nombre, edad, ciudad FROM estudiantes;",
    "SELECT nombre, edad FROM estudiantes WHERE edad >= 18 AND ciudad = 'Arequipa';",
    "SELECT * FROM notas WHERE nota > 15.5 OR nota < 5 AND curso <> 'EDA';"]], r"\fontsize{6.6}{8.4}")
render("inf_err_orden", [parser_block(q, quiet=True)[0] for q in [
    "FROM estudiantes SELECT nombre;",
    "SELECT * WHERE edad > 18 FROM estudiantes;"]])
render("inf_err_omision", [parser_block(q, quiet=True)[0] for q in [
    "SELECT nombre FROM ;",
    "SELECT nombre FROM estudiantes",
    "SELECT FROM estudiantes;",
    "SELECT nombre estudiantes;"]])
render("inf_err_expresion", [parser_block(q, quiet=True)[0] for q in [
    "SELECT * FROM t WHERE edad >= ;",
    "SELECT * FROM t WHERE edad 18;",
    "SELECT * FROM t WHERE edad > 18 AND;",
    "SELECT nombre, FROM estudiantes;"]])

# Trazas completas como terminal (informe, paginas horizontales para las largas)
block, _ = parser_block("SELECT nombre, edad FROM estudiantes WHERE edad >= 18;")
render("term_traza_valida", [block], r"\fontsize{6.3}{8}")
block, _ = parser_block("SELECT a, b FROM t WHERE a > 1 AND b = 'x' OR c <= 2.5;")
render("term_traza_compleja", [block], r"\fontsize{5.4}{6.8}")
block, _ = parser_block("SELECT * WHERE edad > 18 FROM estudiantes;")
render("term_traza_error", [block], r"\fontsize{5.3}{6.8}")


def colorize_find(line):
    if os.path.isdir(line):
        return color("termblue", tex(line), True)
    if line.endswith(".pdf"):
        return color("termerr", tex(line))
    if line.endswith((".cpp", ".hpp")):
        return color("termgreen", tex(line))
    if line.endswith(".sh"):
        return color("termwarn", tex(line), True)
    return color("termfg", tex(line))


fo, _ = run(["find", "parser_ll1", "-not", "-path", "*/terminales/*", "-not", "-path", "*/informe/*",
             "-not", "-path", "*/presentacion/*"])
render("term_arbol", [("find parser_ll1 -not -path '*/terminales/*' -not -path '*/informe/*' "
                       "-not -path '*/presentacion/*' | sort",
                       [colorize_find(l) for l in sorted(fo)])],
       r"\fontsize{6.6}{8.2}")
