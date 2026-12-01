"""Fail when something other mods' scripts use is gone or changed: one missing name stops every script from compiling,
in every mod. Run by ctest (CMakeLists.txt), so by CI too.

  python tools/maintenance/check_api.py            # the declarations, and the example; needs nothing of the game's
  python tools/maintenance/check_api.py --list     # print the [api] lines as the source has them now
  python tools/maintenance/check_api.py --compile --cli <redscript-cli> --bundle <game>/r6/cache/final.redscripts
                                                   # also compile the example, with LTBF and without

script_api.txt, beside this script, has the declarations:

  [api]   the script API (docs/design/mod-api.md): what it has and this list does not is an error too, so that
          nothing gets into the API by accident. A line only goes or changes before its first release.
  [used]  other names published mods use, though they are not in the API

Names, parameters (their names too), results and enum values are compared, not what a function does.
examples/flight_api_example.reds has to use every FlightAPI function and every call of the classes mods extend, with all of it under @if.
"""
import argparse
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
EXAMPLE = "examples/flight_api_example.reds"
GUARD = '@if(ModuleExists("LetThereBeFlight.API"))'
EXTENDED = ("FlightListener", "FlightPermission", "FlightSummonHandler")
# the classes that are API as a whole; only some of VehicleFlightDef's fields are, so those are just listed
API = ("FlightAPI", "FlightEndReason", "FlightGuidance") + EXTENDED
MODULES = {"src/redscript/Module.reds.in": "LetThereBeFlight", "src/redscript_modules/api.reds": "LetThereBeFlight.API"}


def clean(text):
    """The source without comments, with its strings emptied (a brace in one is no brace)."""
    return re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', lambda m: '""' if m.group()[0] == '"' else " ", text, flags=re.S)


def squeeze(text):
    return re.sub(r"\s*([(),:<>])\s*", r"\1", " ".join(text.split())).replace(",", ", ").replace(":", ": ")


def signature(head):
    """(name, declaration) of a function's head, or None. A missing result is Void."""
    m = re.search(r"\bfunc\s+(\w+)\s*\(", head)
    if not m:
        return None
    depth, end = 0, None
    for i in range(m.end() - 1, len(head)):
        depth += {"(": 1, ")": -1}.get(head[i], 0)
        if depth == 0:
            end = i
            break
    if end is None:
        return None
    result = re.match(r"\s*->\s*([^=]+)", head[end + 1:])
    static = "static " if re.search(r"\bstatic\b", head[:m.start()]) else ""
    return m.group(1), f"{static}{m.group(1)}({squeeze(head[m.end():end])}) -> {squeeze(result.group(1)) if result else 'Void'}"


def declarations(text):
    """Every class, enum value, field and function of a source, as "Owner.declaration" lines ("global" for a function
    outside a class). A private one has "private " in front; wraps and replacements declare nothing."""
    found, stack, buf = [], [], ""

    def member(head):
        owner = stack[-1][1] if stack else "global"
        annotated = re.search(r"@(\w+)\s*\(\s*(\w+)\s*\)\s*(?!.*@\w+\s*\(\s*\w+\s*\))", head, re.S)
        if not stack and annotated:
            if annotated.group(1) not in ("addMethod", "addField"):
                return
            owner = annotated.group(2)
        hidden = "private " if re.search(r"\b(private|protected)\b", re.split(r"\b(?:func|let)\b", head)[0]) else ""
        found_function = signature(head)
        if found_function:
            found.append(f"{hidden}{owner}.{found_function[1]}")
            return
        field = re.search(r"\blet\s+(\w+)\s*:\s*([^=]+)", head)
        if field:
            found.append(f"{hidden}{owner}.let {field.group(1)}: {squeeze(field.group(2))}")

    for c in clean(text):
        if c not in "{};":
            buf += c
            continue
        head, buf = buf.strip(), ""
        declares = not stack or stack[-1][0] == "class"
        if c == "{":
            kind = re.search(r"\b(class|struct|enum)\s+(\w+)(?:\s+extends\s+(\w+))?", head) if not stack else None
            if kind:
                found.append(f"{kind.group(1)} {kind.group(2)}" + (f" extends {kind.group(3)}" if kind.group(3) else ""))
                stack.append(("enum" if kind.group(1) == "enum" else "class", kind.group(2)))
            else:
                if declares:
                    member(head)
                stack.append(("body", ""))
        elif c == "}":
            if stack:
                kind, name = stack.pop()
                if kind == "enum":
                    found += [f"{name}.{' '.join(v.split())}" for v in head.split(",") if v.strip()]
        elif declares:
            member(head)
    return found


def is_api(line):
    return any(re.match(rf"(?:(?:class|enum) {name}\b|{name}\.)", line) for name in API)


def read_list(path):
    lists, section = {"api": [], "used": []}, None
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            section = line.strip("[]")
            if section not in lists:
                raise SystemExit(f"{path.name}:{n}: no such section: {line}")
        elif section is None:
            raise SystemExit(f"{path.name}:{n}: a declaration before the first section")
        else:
            lists[section].append(line)
    return lists


def check_example(text, source):
    """What the example leaves out, and code of it that is under no @if."""
    errors, code = [], clean(text)
    for line in source:
        m = re.match(r"FlightAPI\.static (\w+)\(", line)
        if m and not re.search(rf"\bFlightAPI\.{m.group(1)}\(", code):
            errors.append(f"{EXAMPLE} does not use FlightAPI.{m.group(1)}")
    for name in EXTENDED:
        body = re.search(rf"class \w+ extends {name}\b.*?\n}}", code, re.S)
        for line in source:
            m = re.match(rf"{name}\.(\w+)\(", line)
            if m and not (body and re.search(rf"\bfunc {m.group(1)}\(", body.group())):
                errors.append(f"{EXAMPLE} has no {name} with {m.group(1)}")
    previous = ""
    for n, line in enumerate(text.splitlines(), 1):
        if re.match(r"(?:public|private|protected|abstract|final|native|static|class|enum|func)\b|@(?!if\b)", line) and previous != GUARD:
            errors.append(f"{EXAMPLE}:{n}: not under {GUARD}")
        if line.strip():
            previous = line.strip()
    return errors


def compile_example(root, cli, bundle):
    """The example with LTBF and without it. A wrong call has to fail with LTBF, or the @if was never true."""
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        good, bad = pathlib.Path(tmp, "good"), pathlib.Path(tmp, "bad")
        text = (root / EXAMPLE).read_text(encoding="utf-8")
        for folder, body in ((good, text), (bad, text.replace("FlightAPI.IsLocked(", "FlightAPI.NotThere("))):
            folder.mkdir()
            (folder / "example.reds").write_text(body, encoding="utf-8")
        module = pathlib.Path(tmp, "module")
        module.mkdir()
        (module / "module.reds").write_text("module LetThereBeFlight\n", encoding="utf-8")
        ltbf = [root / "src/redscript", root / "src/redscript_modules", module]
        for name, sources, compiles in (("without LTBF", [good], True), ("with LTBF", [good] + ltbf, True),
                                        ("with LTBF, a wrong call", [bad] + ltbf, False),
                                        ("without LTBF, a wrong call", [bad], True)):
            args = [str(cli), "lint", "-b", str(bundle)]
            for s in sources:
                args += ["-s", str(s)]
            r = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
            said = r.stdout + r.stderr
            # it exits 0 on errors too
            ok = "Lint successful" in said and "ERROR" not in said
            print(f"compiled {name}: {'yes' if ok else 'no'}{'' if ok == compiles else ' (WRONG)'}")
            if ok != compiles:
                errors.append(f"the example {name} {'compiles' if ok else 'does not compile'}:\n"
                              + "\n".join(line for line in said.splitlines() if "WARN" not in line)[-1500:])
    return errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=pathlib.Path, default=HERE.parent.parent, help="the repo (default: this one)")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--compile", action="store_true")
    ap.add_argument("--cli", type=pathlib.Path)
    ap.add_argument("--bundle", type=pathlib.Path)
    args = ap.parse_args()
    root = args.root

    source = []
    for path in sorted((root / "src/redscript").rglob("*.reds")):
        if "codeware" not in path.parts:
            source += declarations(path.read_text(encoding="utf-8-sig"))
    for path, name in MODULES.items():
        if (root / path).exists() and re.search(rf"^\s*module {re.escape(name)}\s*$", (root / path).read_text(encoding="utf-8-sig"), re.M):
            source.append(f"module {name}")
    for path in sorted((root / "src/tweaks").glob("*.tweak")):
        source += [f"record {name}" for name in re.findall(r"^([\w.]+)\s*:\s*[\w.]+", clean(path.read_text(encoding="utf-8-sig")), re.M)]

    api = [line for line in source if is_api(line)]
    if args.list:
        print("\n".join(api))
        return 0

    lists, have = read_list(root / "tools/maintenance/script_api.txt"), set(source)
    errors = [f"gone or changed ([{section}]): {line}" for section in lists for line in lists[section] if line not in have]
    listed = set(lists["api"])
    errors += [f"not in script_api.txt's [api]: {line}" for line in api if line not in listed]
    errors += check_example((root / EXAMPLE).read_text(encoding="utf-8"), source)
    if args.compile:
        if not (args.cli and args.cli.exists() and args.bundle and args.bundle.exists()):
            raise SystemExit("--compile needs --cli and --bundle, and both files")
        errors += compile_example(root, args.cli, args.bundle)

    for e in errors:
        print(e)
    print(f"check_api: {len(lists['api'])} API and {len(lists['used'])} other declarations, "
          + (f"{len(errors)} errors" if errors else "all there"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
