"""Check out the pinned OpenSmash source and apply one complete platform patch."""
import argparse
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
url, tag, commit = (root / "UPSTREAM.txt").read_text().splitlines()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("platform", choices=["windows", "mac"])
parser.add_argument("destination", type=Path)
parser.add_argument("--local", dest="repository", type=Path, help="Use an existing upstream Git clone")
args = parser.parse_args()
dest = args.destination.resolve()
if dest.exists():
    parser.error("Choose a new destination")
patch = root / "patches" / args.platform / "lvl9000.patch"
source = str(args.repository.resolve()) if args.repository else url
options = ["--no-local"] if args.repository else []
subprocess.run(["git", "clone", "--branch", tag, "--single-branch", "--depth", "1",
                "--no-checkout", *options, source, dest], check=True)
rev = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=dest, text=True).strip()
if rev != commit:
    raise SystemExit("Unexpected upstream revision")
subprocess.run(["git", "-c", "core.autocrlf=false", "checkout", "--detach", commit],
               cwd=dest, check=True)
subprocess.run(["git", "apply", "--whitespace=nowarn", patch], cwd=dest, check=True)
if args.platform == "windows":
    subprocess.run(["git", "apply", root / "scripts/overlay512.patch"], cwd=dest, check=True)
print("Patched", dest)
