from ultralytics import YOLO

model = YOLO("yolo26n.pt")  # pretrained YOLO26 nano (downloads automatically)

model.train(
    data="dataset/data.yaml",
    epochs=100,
    imgsz=320,      # same size the Pi runs (--imgsz 320)
    batch=16,
    device="mps",   # Apple GPU. Use "cpu" if this errors, or 0 on an NVIDIA GPU
    project="runs",
    name="river_trash",
    exist_ok=True,
    patience=20,    # stop early if no improvement for 20 epochs
)
