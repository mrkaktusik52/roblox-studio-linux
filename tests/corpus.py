"""Exercise an external rbx-test-files checkout. Never write into the corpus."""
import argparse
import collections
import json
import pathlib
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine")
    parser.add_argument("corpus", type=pathlib.Path)
    args = parser.parse_args()
    files = sorted(p for p in args.corpus.rglob("*.rbx*") if p.suffix in
                   (".rbxlx", ".rbxl", ".rbxm", ".rbxmx"))
    if not files:
        parser.error("no place or model files found")
    stats = collections.Counter()
    with tempfile.TemporaryDirectory() as output, subprocess.Popen(
        [args.engine, "serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        text=True, encoding="utf-8"
    ) as proc:
        def request(**msg):
            proc.stdin.write(json.dumps(msg) + "\n")
            proc.stdin.flush()
            return json.loads(proc.stdout.readline())

        for index, file in enumerate(files):
            opened = request(op="open", path=str(file))
            if "error" in opened:
                print(file, "open failure", opened["error"])
                continue
            stats["opened"] += 1
            if opened["status"]["warnings"]:
                stats["import warnings"] += 1
                print(file, "warnings", opened["status"]["warnings"][0])
            dst = pathlib.Path(output) / (str(index) + file.suffix)
            copy = request(op="save", path=str(dst))
            if "error" in copy or file.read_bytes() != dst.read_bytes():
                raise RuntimeError(f"unmodified copy changed: {file}")
            stats["identical copy"] += 1
            if "error" in request(op="snapshot"):
                raise RuntimeError(f"snapshot failed: {file}")
            # Force reserialization separately from byte-exact Save As.
            for kind, suffix in (("same", file.suffix),
                                 ("other", file.suffix.removesuffix('x')
                                  if file.suffix.endswith('x') else file.suffix + "x")):
                new = pathlib.Path(output) / (str(index) + kind + suffix)
                saved = request(op="copy_file", path=str(new))
                if "error" in saved:
                    print(file.relative_to(args.corpus), kind, saved["error"])
                else:
                    stats[kind + " verified"] += 1
        proc.stdin.close()
        if proc.wait(timeout=10):
            raise RuntimeError("engine failed")
    print(len(files), dict(stats))
    if stats['opened'] != len(files):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
