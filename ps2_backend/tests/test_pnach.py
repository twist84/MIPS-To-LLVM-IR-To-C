"""Differential fixtures for the strict, read-only PNACH subset."""
from dataclasses import asdict
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from common.ps2_patches import discover_pnach, parse_pnach, select_groups


def main():
    cli = Path(sys.argv[1]).resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix="native-pnach-") as folder:
        root = Path(folder).resolve()
        path = root / "De2dF62d.PNACH"
        def invoke(command, args, expected=None, ok=True):
            nonlocal count
            run = subprocess.run([str(cli), command, *map(str, args)], capture_output=True,
                                 encoding="utf-8", errors="replace")
            assert run.returncode == (0 if ok else 1), (command, args, run)
            if ok:
                result = json.loads(run.stdout)
                if command == "find-pnach" and expected is not None:
                    assert Path(result) == Path(expected), (result, expected)
                else:
                    assert result == expected, (result, expected)
            else:
                assert not run.stdout, run
            count += 1

        def compare(raw):
            path.write_bytes(raw)
            try:
                patch = parse_pnach(raw)
            except (ValueError, UnicodeError):
                invoke("pnach", [path], ok=False)
                return None
            invoke("pnach", [path], asdict(patch))
            assert path.read_bytes() == raw
            return patch

        raw = ("\ufeffgametitle=Game é\r\n"
               "[Wide 16:9]\r\nGsAspectRatio=16:9\r\nDescription=UI // comment\r\n"
               "patch=1,EE,00100000,word,12345678\r\n"
               "patch=0,ee,20100004,word,00000001\r\n"
               "[Typed]\u2028\u2003author\u00a0= Tester\u2003\u2029"
               "patch=1,EE,00000008,extended,000000FE\n"
               "patch=2,EE,10000009,extended,0000ABCD\n"
               "patch=1,EE,2000000B,extended,12345678\n"
               "[Wide 4:3]\ngsaspectratio=4:3\npatch=1,EE,00000040,byte,00000001\n"
               "[Overlap]\npatch=0,EE,00000009,byte,00000001\n"
               "[Empty]\n").encode("utf-8")
        patch = compare(raw)
        assert patch is not None
        for names in [[], ["Typed"], ["Typed", "Wide 16:9"], ["Wide 16:9", "Typed"],
                      ["Typed", "Overlap"], ["Wide 16:9", "Wide 4:3"],
                      ["Empty"], ["Unknown"], ["Typed", "Typed"]]:
            try:
                expected = [asdict(write) for write in select_groups(patch, names)]
            except ValueError:
                invoke("pnach-select", [path, *names], ok=False)
            else:
                invoke("pnach-select", [path, *names], expected)
        for line in ["patch=1,EE,00100000,word,12345678",
                     "patch=1,EE,201FFFFF,byte,000000FF",
                     "patch=1,EE,01FFFFFC,word,FFFFFFFF",
                     "patch=1,EE,01FFFFFD,word,FFFFFFFF",
                     "patch=1,EE,FFFFFFFF,word,00000000",
                     "patch=1,EE,30000000,extended,00000000",
                     "patch=3,EE,00000000,word,00000000",
                     "patch=1,IOP,00000000,word,00000000",
                     "patch=1,EE,00000000,short,00010000",
                     "patch=1,EE,00000000,byte,00000100",
                     "patch=1,EE,00000000,extended,00000100",
                     "patch=1,EE,00000000,word,0",
                     "patch=1,EE,00000000,double,00000000",
                     "patch=1,EE,00000000,word,00000000,extra",
                     "patch=1,EE,00000000,word",
                     "gsaspectratio=1:1", "description=", "invalid=1",
                     "author=one\nauthor=two", "gametitle=late", "[A]", "[]", "[ ]", "[B"]:
            compare(("[A]\n" + line + "\n").encode())
        for data in [b"", b"gametitle=only", b"patch=1,EE,00000000,word,00000000",
                     b"gametitle=one\ngametitle=two\n[A]", b"[A]\n// \xff",
                     b"[A]\n// \xc0\x80", b"[A]\n// \xed\xa0\x80", b"[A]\n// \xf4\x90\x80\x80"]:
            compare(data)
        path.write_bytes(raw)
        invoke("find-pnach", [root, "DE2DF62D"], str(discover_pnach(root, "DE2DF62D")))
        invoke("find-pnach", [root, "00000000"], None)
        invoke("find-pnach", [root / "missing", "DE2DF62D"], None)
        invoke("find-pnach", [root, "bad"], ok=False)
        alias = root / "DE2DF62D.pnach"
        if not alias.exists():
            alias.write_bytes(raw)
            invoke("find-pnach", [root, "DE2DF62D"], ok=False)
            alias.unlink()
        target = root / "00000000.pnach"
        target.mkdir()
        invoke("find-pnach", [root, "00000000"], ok=False)
        link = root / "12345678.pnach"
        try:
            link.symlink_to(path)
        except (NotImplementedError, OSError):
            pass
        else:
            invoke("find-pnach", [root, "12345678"], ok=False)
            invoke("pnach", [link], ok=False)
    print(f"native PNACH differential: {count} cases passed")


if __name__ == "__main__":
    main()
