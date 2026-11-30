import sys
from ultralytics import YOLO

model = YOLO("runs/river_trash/weights/best.pt")

# Scores on the test split (images not used in training)
m = model.val(data="dataset/data.yaml", split="test", imgsz=320)
print(f"mAP50 {m.box.map50:.3f}  mAP50-95 {m.box.map:.3f}  "
      f"precision {m.box.mp:.3f}  recall {m.box.mr:.3f}")

# Optional: python test.py my_river_photo.jpg  -> saves image with boxes in runs/
if len(sys.argv) > 1:
    model.predict(source=sys.argv[1], imgsz=320, conf=0.5, save=True)
