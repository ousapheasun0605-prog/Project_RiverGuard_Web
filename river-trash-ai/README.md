# Floating Trash Detection – 3 Classes

| ID | Class | What |
|----|-------|------|
| 0 | bottle | Floating plastic bottles |
| 1 | plastic_bag | Floating plastic bags |
| 2 | can | Floating aluminum / metal cans |

Wrappers and other debris are **not** detected. In merged data their boxes are removed.

## 1. Setup (Mac)
```
cd river-trash-ai
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

## 2. Get data
Download each public dataset in **YOLO format** (Roboflow: Export → "YOLOv8"/"YOLO").
Unzip each into its own folder under `sources/`, e.g. `sources/plastic_bottles/` (must contain its `data.yaml`).
Datasets only in COCO/VOC format: convert to YOLO first (Roboflow can do it on upload).

Add your own IMX708 photos the same way: label in Roboflow with the 3 class names above, export YOLO, put in `sources/`.
Include photos with **no trash** (water, reflections, plants) to cut false detections.

## 3. Merge
```
python merge_datasets.py --clean
```
Copies images into `dataset/train|valid|test`, keeps only bottle / bag / can, renumbers to 0/1/2.
Prints which source classes were kept. If a class name was missed (e.g. "PET"), add it to `MAP` at the top of the script.
Sources without their own split are split 70/20/10.

## 4. Train
```
python train.py
```
YOLO26 nano (`yolo26n.pt`), imgsz 320 (same as the Pi), Apple GPU (`mps`). Result: `runs/river_trash/weights/best.pt`.

## 5. Test
```
python test.py                  # mAP50, precision, recall on test split
python test.py river_photo.jpg  # also saves the photo with boxes
```

## 6. Export to the Pi (NCNN)
```
python export.py
scp -r runs/river_trash/weights/best_ncnn_model riverguard@192.168.100.178:~/riverguard/pi/models/v4_3class_320_ncnn_model
```
On the Pi:
```
python3 detect_stream.py --model ~/riverguard/pi/models/v4_3class_320_ncnn_model --imgsz 320
```
Class names come from the model, so nothing else changes on the Pi.
