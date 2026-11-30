from ultralytics import YOLO

model = YOLO("runs/river_trash/weights/best.pt")
path = model.export(format="ncnn", imgsz=320)
print("\nNCNN model folder:", path)
print("Copy to Pi:  scp -r", path, "riverguard@192.168.100.178:~/riverguard/pi/models/v4_3class_320_ncnn_model")
print("Run on Pi:   python3 detect_stream.py --model ~/riverguard/pi/models/v4_3class_320_ncnn_model --imgsz 320")
