"""The functions our source defines, by qualified name: which are in headers (inline)
and which are in .cpp files. A rough C++ reader, good enough to look names up."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP = ("TextRows",)

_QUAL = re.compile(r"((?:[A-Za-z_]\w*(?:<[^<>;{}()]*>)?\s*::\s*)+(?:~\s*)?(?:operator\s*(?:\(\)|[^\s(]+)|[A-Za-z_]\w*))\s*\(")
_CLASS = re.compile(r"\b(?:class|struct)\s+(?:[A-Z_]+_API\s+)?([A-Za-z_]\w*)\s*(?::[^;{]*)?\{")
_MEMBER = re.compile(r"(?:^|[\s*&;}])(~?\s*[A-Za-z_]\w*|operator\s*(?:\(\)|[^\s(]+))\s*\(")


def strip_templates(name):
    prev = None
    while prev != name:
        prev = name
        name = re.sub(r"<[^<>]*>", "", name)
    return name.replace(" ", "")


def _strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', text)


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


def index():
    """{name: 'h' or 'cpp'} of every function defined, by qualified name without template arguments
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
