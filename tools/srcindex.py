"""The functions our source defines, by qualified name: which are in headers (inline)
and which are in .cpp files. A rough C++ reader, good enough to look names up."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP = ("TextRows",)

_QUAL = re.compile(r"((?:[A-Za-z_]\w*(?:<[^<>;{}()]*>)?\s*::\s*)+(?:~\s*)?(?:operator\s*(?:\(\)|[^\s(]+)|[A-Za-z_]\w*))\s*\(")
_CLASS = re.compile(r"\b(?:class|struct)\s+(?:[A-Z_]+_API\s+)?([A-Za-z_]\w*)\s*(?::[^;{]*)?\{")
_MEMBER = re.compile(r"(?:^|[\s*&;}])(~?\s*[A-Za-z_]\w*|operator\s*(?:\(\)|[^\s(]+))\s*\(")
_FREE = re.compile(r"(?<![\w:.>~])(operator\s*(?:\(\)|[^\s(]+)|[A-Za-z_]\w*)\s*\(")
_OPENS_SCOPE = re.compile(r"(?:\bnamespace(?:\s+\w+)?|\bextern\s*\"C\"(?:\+\+)?)\s*$")
_KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "catch", "do", "else", "case", "new", "delete",
             "throw", "decltype", "alignof", "static_assert", "defined", "__declspec", "__attribute__", "alignas"}


# our typedefs as the PC's decorated names spell them
_TYPEDEFS = {"TCHAR": "char", "ANSICHAR": "char", "BYTE": "unsigned char", "SBYTE": "signed char",
             "WORD": "unsigned short", "SWORD": "short", "DWORD": "unsigned long", "BITFIELD": "unsigned long",
             "INT": "int", "UBOOL": "int", "UINT": "unsigned int", "PTRINT": "int", "QWORD": "unsigned __int64",
             "SQWORD": "__int64", "FLOAT": "float", "DOUBLE": "double"}
_BUILTIN = {"char", "short", "int", "long", "float", "double", "bool", "void", "unsigned", "signed", "__int64",
            "wchar_t"}


def signature(params):
    """A parameter list reduced to its types, as our source and the PC's names both give it:
    names, defaults, const and class/struct/enum dropped, our typedefs spelled out."""
    out, depth, cur = [], 0, ""
    for c in params + ",":
        if c in "<(":
            depth += 1
        elif c in ">)":
            depth -= 1
        if c == "," and depth == 0:
            out.append(cur)
            cur = ""
        else:
            cur += c
    types = []
    for p in out:
        p = p.split("=")[0]
        toks = [t for t in re.findall(r"\w+|[*&<>,]", p) if t not in ("const", "class", "struct", "enum", "union", "volatile")]
        if len(toks) > 1 and re.fullmatch(r"[A-Za-z_]\w*", toks[-1]) and toks[-1] not in _BUILTIN and \
                toks[-1] not in _TYPEDEFS and (toks[-2] in "*&" or re.fullmatch(r"\w+", toks[-2])):
            toks = toks[:-1]
        # a C struct is named by its tag on the PC (_KarmaTriListData) and by its typedef here
        toks = " ".join(_TYPEDEFS.get(t, t).lstrip("_") if t != "__int64" else t for t in toks).split()
        if toks and toks != ["void"]:
            types.append("".join(toks))
    return ",".join(types)


def strip_templates(name):
    prev = None
    while prev != name:
        prev = name
        name = re.sub(r"<[^<>]*>", "", name)
    return name.replace(" ", "")


_LEXEMES = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])+'""", re.S)


def _strip_comments(text):
    """Comments out, string and character literals emptied, in one pass from the left, so that
    a '//' in a string or a '{' in a character is not taken for code."""
    def blank(m):
        t = m.group(0)
        return t[0] * 2 if t[0] in "\"'" else ("\n" * t.count("\n") or " ")
    return _LEXEMES.sub(blank, text)


def _strip_preprocessor(text):
    """Blank out preprocessor lines, continuations included: a macro's body is not a definition."""
    return re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)


def _close(text, k, open_="(", close=")"):
    """The index just past the bracket that closes the one at text[k]."""
    depth = 0
    for j in range(k, len(text)):
        if text[j] == open_:
            depth += 1
        elif text[j] == close:
            depth -= 1
            if depth == 0:
                return j + 1
    return len(text)


def _is_definition(text, k):
    """After a parameter list ending at k: does a body follow (not a ';')?"""
    j = k
    while j < len(text):
        c = text[j]
        if c == "{":
            return True
        if c == ";":
            return False
        if c == "(":
            j = _close(text, j)
            continue
        j += 1
    return False


def _keys(name, params):
    """The index's keys for a definition: its name, name + '()' when it takes no parameters,
    and name + '(copy)' when it takes only a const reference to its own class."""
    keys = [name]
    params = params.strip()
    if params in ("", "void"):
        keys.append(name + "()")
    cls = name.rsplit("::", 2)[-2] if name.count("::") else ""
    if cls and re.fullmatch(rf"(const\s+)?{re.escape(cls)}\s*(const\s*)?&\s*\w*", params):
        keys.append(name + "(copy)")
    return keys


def _members(out, cls, body, kind):
    """The member functions defined in a class body, at the class's own level."""
    # blank out nested bodies
    flat, depth = [], 0
    for c in body:
        if c == "{":
            depth += 1
            flat.append("{" if depth == 1 else " ")
        elif c == "}":
            flat.append("}" if depth == 1 else " ")
            depth -= 1
        else:
            flat.append(c if depth == 0 else " ")
    flat = "".join(flat)
    for mm in _MEMBER.finditer(flat):
        k = flat.find("(", mm.start(1))
        end = _close(flat, k)
        if _is_definition(flat, end):
            name = f"{cls}::{re.sub(r'\s', '', mm.group(1))}"
            for key in _keys(name, flat[k + 1:end - 1]):
                out.setdefault(key, kind)


def _top_level(text):
    """The text with everything inside braces blanked out, except a namespace's or an extern "C"
    block's, whose contents are at file level."""
    flat, stack, hidden, last = [], [], 0, 0
    for m in re.finditer(r"[{}]", text):
        k = m.start()
        flat.append(" " * (k - last) if hidden else text[last:k])
        if text[k] == "{":
            opaque = not _OPENS_SCOPE.search(text[max(0, k - 80):k])
            flat.append(" " if hidden else "{")
            stack.append(opaque)
            hidden += opaque
        else:
            if stack:
                hidden -= stack.pop()
            flat.append(" " if hidden else "}")
        last = k + 1
    flat.append(" " * (len(text) - last) if hidden else text[last:])
    return "".join(flat)


def _free(out, text, kind):
    """The functions defined outside any class, under their bare names."""
    flat = _top_level(_strip_preprocessor(text))
    for m in _FREE.finditer(flat):
        name = re.sub(r"\s", "", m.group(1))
        if name in _KEYWORDS:
            continue
        # a definition follows a type: a name, '*', '&' or a template's '>'
        before = flat[:m.start()].rstrip()
        if not before or before[-1] not in "*&>" and not before[-1].isalnum() and before[-1] != "_":
            continue
        k = m.end() - 1
        end = _close(flat, k)
        rest = flat[end:end + 40].lstrip()
        rest = re.sub(r"^(?:throw\s*\(\s*\)|noexcept)\s*", "", rest)
        if rest.startswith("{"):
            params = flat[k + 1:end - 1]
            # free functions are overloaded by their parameters' types (Parse has a dozen), so
            # each is also listed as name#types
            for key in _keys(name, params) + [f"{name}#{signature(params)}"]:
                if out.get(key) != "cpp":
                    out[key] = kind


def index():
    """{name: 'h' or 'cpp'} of every function defined, by qualified name without template arguments
    (a free function by its bare name)
    or parameters; a definition with no parameters is also listed as name + '()', and a copy
    constructor or assignment as name + '(copy)'."""
    out = {}
    for path in sorted((ROOT / "src").rglob("*")):
        if path.suffix not in (".h", ".cpp", ".c", ".inl") or any(s in path.parts for s in SKIP):
            continue
        kind = "h" if path.suffix in (".h", ".inl") else "cpp"
        text = _strip_comments(path.read_text(errors="replace"))
        for m in _QUAL.finditer(text):
            end = _close(text, m.end() - 1)
            if _is_definition(text, end):
                name = strip_templates(m.group(1))
                for key in _keys(name, text[m.end():end - 1]):
                    if out.get(key) != "cpp":
                        out[key] = kind
        if path.parent.name != "CppText":
            _free(out, text, kind)
        for m in _CLASS.finditer(text):
            start = m.end() - 1
            end = _close(text, start, "{", "}")
            _members(out, m.group(1), text[start + 1:end - 1], kind)
        # a CppText header is the inside of the class it is named after, which includes it
        if path.parent.name == "CppText":
            _members(out, path.stem, text, kind)
    return out


if __name__ == "__main__":
    import sys
    idx = index()
    for n in sys.argv[1:]:
        print(n, idx.get(strip_templates(n)))
    print(len(idx), "functions,", sum(1 for v in idx.values() if v == "h"), "in headers")
