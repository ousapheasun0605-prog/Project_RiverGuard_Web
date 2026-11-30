"""Merge YOLO-format datasets into dataset/ with only 3 classes:
   0 bottle, 1 plastic_bag, 2 can.  All other classes are dropped.

Put each downloaded dataset (YOLO format, with its own data.yaml) in sources/:
    sources/plastic_bottles/data.yaml
    sources/roboflow_floating_waste/data.yaml
    ...
Run:   python merge_datasets.py            (add --clean to empty dataset/ first)

Splits: if a source already has train/valid/test, they are kept.
Otherwise images are split 70/20/10.
Images left with no boxes are kept as "no trash" examples (helps false
detections). Use --drop-empty to skip them.
"""
import argparse, hashlib, random, shutil
from pathlib import Path
import yaml

# Source class name (lower case, - and _ as space) -> our class id
MAP = {
    "bottle": 0, "bottles": 0, "plastic bottle": 0, "plastic bottles": 0,
    "pet bottle": 0, "water bottle": 0,
    "plastic bag": 1, "plastic bags": 1, "bag": 1, "bags": 1, "plastic_bag": 1,
    "can": 2, "cans": 2, "aluminum can": 2, "aluminium can": 2,
    "metal can": 2, "tin can": 2, "soda can": 2,
}
IMG_EXT = {".jpg", ".jpeg", ".png", ".bmp", ".webp"}
SPLITS = {"train": "train", "valid": "valid", "val": "valid", "test": "test"}

ROOT = Path(__file__).parent
OUT = ROOT / "dataset"


def norm(name):
    return str(name).lower().replace("_", " ").replace("-", " ").strip()


def load_names(yaml_path):
    names = yaml.safe_load(yaml_path.read_text())["names"]
    return dict(enumerate(names)) if isinstance(names, list) else {int(k): v for k, v in names.items()}


def find_images(folder):
    return [p for p in folder.rglob("*") if p.suffix.lower() in IMG_EXT]


def label_for(img):
    # .../images/x.jpg -> .../labels/x.txt
    parts = list(img.parts)
    for i in range(len(parts) - 1, -1, -1):
        if parts[i] == "images":
            parts[i] = "labels"
            break
    return Path(*parts).with_suffix(".txt")


def split_of(img, src):
    for part in img.relative_to(src).parts:
        if part.lower() in SPLITS:
            return SPLITS[part.lower()]
    return None


def random_split():
    r = random.random()
    return "train" if r < 0.7 else "valid" if r < 0.9 else "test"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sources", default=str(ROOT / "sources"))
    ap.add_argument("--drop-empty", action="store_true")
    ap.add_argument("--clean", action="store_true")
    args = ap.parse_args()
    random.seed(0)

    if args.clean:
        for s in ("train", "valid", "test"):
            shutil.rmtree(OUT / s, ignore_errors=True)
    for s in ("train", "valid", "test"):
        for k in ("images", "labels"):
            (OUT / s / k).mkdir(parents=True, exist_ok=True)

    total = {"img": 0, "empty": 0, 0: 0, 1: 0, 2: 0}
    for yml in sorted(Path(args.sources).glob("*/data.yaml")):
        src = yml.parent
        names = load_names(yml)
        remap = {i: MAP[norm(n)] for i, n in names.items() if norm(n) in MAP}
        print(f"\n[{src.name}] classes: {names}")
        print(f"  kept: { {names[i]: ['bottle','plastic_bag','can'][j] for i, j in remap.items()} }")
        if not remap:
            print("  no matching classes, skipped (add names to MAP if needed)")
            continue

        n = 0
        for img in find_images(src):
            lbl = label_for(img)
            lines = []
            if lbl.exists():
                for line in lbl.read_text().splitlines():
                    p = line.split()
                    if len(p) >= 5 and int(float(p[0])) in remap:
                        cid = remap[int(float(p[0]))]
                        lines.append(" ".join([str(cid)] + p[1:]))
                        total[cid] += 1
            if not lines:
                if args.drop_empty:
                    continue
                total["empty"] += 1
            split = split_of(img, src) or random_split()
            h = hashlib.md5(str(img).encode()).hexdigest()[:8]
            stem = f"{src.name}_{img.stem}_{h}"
            shutil.copy2(img, OUT / split / "images" / (stem + img.suffix.lower()))
            (OUT / split / "labels" / (stem + ".txt")).write_text("\n".join(lines) + ("\n" if lines else ""))
            n += 1
        total["img"] += n
        print(f"  copied {n} images")

    print(f"\nDone: {total['img']} images ({total['empty']} with no trash). "
          f"Boxes: bottle {total[0]}, plastic_bag {total[1]}, can {total[2]}")
    for s in ("train", "valid", "test"):
        print(f"  {s}: {len(find_images(OUT / s / 'images'))} images")


if __name__ == "__main__":
    main()
