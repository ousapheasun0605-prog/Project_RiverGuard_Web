#!/usr/bin/env python3
# RiverGuard: Pi 4B + IMX708 sees trash -> tells ESP32-S3 where it is.
# Link: jumper wires, Pi /dev/serial0 (GPIO14 TX pin 8 -> S3 GPIO10, GPIO15 RX pin 10 <- S3 GPIO11, GND-GND), 115200.
#   Pi setup: sudo raspi-config -> Interface -> Serial Port: login shell NO, hardware port YES, reboot.
#   USB cable instead: set PORT = "/dev/ttyACM0" and PI_LINK_UART 0 in the ESP32 config.h.
#
# Sends one line ~10 times per second:
#   T,<offset>,<size>   trash seen. offset -100 (far left) .. 0 (center) .. +100 (far right)
#                       size = box area in % of the frame (bigger = closer)
#   N                   no trash (lost for more than LOST_S)
# ESP32 stops the motors by itself if no line arrives for 1.5 s.
#
# Speed: camera + window run at full speed; YOLO runs in its own thread on the newest frame.
# For 2-3x faster YOLO on the Pi 4, export once to NCNN (same folder as this script):
#   yolo export model=yolov8n.pt format=ncnn imgsz=256
# The script uses yolov8n_ncnn_model/ automatically if it exists.
#
# pip install ultralytics pyserial   (picamera2 comes with Raspberry Pi OS)
# Run: python3 pi_trash_follow.py --go     (--go arms the motors; without it the ESP32 only prints)
#      own model: --model ~/riverguard/pi/models/v3_best_320_ncnn_model --imgsz 320
#      add --show to see the camera window

import os, sys, time, threading
import serial
from picamera2 import Picamera2
from ultralytics import YOLO

PORT, BAUD = "/dev/serial0", 115200
W, H = 640, 480
MODEL_PT = "yolov8n.pt"           # swap for your own trash model later
MODEL_NCNN = "yolov8n_ncnn_model" # faster version (see export line above)
IMGSZ = 256                       # YOLO input size: smaller = faster, but small/far trash is missed
                                  # (must match imgsz used for the NCNN export)
TRASH = {"bottle", "cup", "bowl", "handbag", "backpack"}  # COCO classes closest to plastic trash
CONF = 0.35                       # min detection confidence; raise (e.g. 0.5) if it detects wrong things
SEND_HZ = 10
LOST_S = 0.7                      # keep last target this long before saying "N" (YOLO misses frames)
SMOOTH = 0.5                      # 0..1, higher = smoother offset but slower reaction
SHOW = "--show" in sys.argv
GO = "--go" in sys.argv
def arg(name, default):             # --model PATH  --imgsz 320  --conf 0.4
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv[:-1] else default
MODEL_ARG = arg("--model", None)    # your own trash model (e.g. ~/riverguard/pi/models/v3_best_320_ncnn_model)
IMGSZ = int(arg("--imgsz", IMGSZ))
CONF = float(arg("--conf", CONF))

def open_serial():
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = PORT, BAUD, 0
    s.dtr = False                 # don't reset the ESP32-S3 when opening
    s.rts = False
    s.open()
    return s

def try_serial():
    try:
        return open_serial()
    except serial.SerialException as e:
        print(f"WARNING: no ESP32 on {PORT} ({e.strerror or e}). Camera only, will keep retrying.")
        return None

ser = try_serial()
if GO and ser is None:
    print("WARNING: --go given but no ESP32 connected; boat will arm when it is plugged in.")
last_retry = time.time()
here = os.path.dirname(os.path.abspath(__file__))
ncnn = os.path.join(here, MODEL_NCNN)
if MODEL_ARG:
    model = YOLO(os.path.expanduser(MODEL_ARG), task="detect"); print("Model:", MODEL_ARG, "imgsz", IMGSZ)
elif os.path.isdir(ncnn):
    model = YOLO(ncnn, task="detect"); print("Model: NCNN (fast)")
else:
    model = YOLO(MODEL_PT); print("Model: PyTorch (slow). Export to NCNN for more fps, see top of file.")
TRASH_IDS = [i for i, n in model.names.items() if n in TRASH]
if MODEL_ARG and not TRASH_IDS:
    TRASH_IDS = None                # own trash model: every class it knows counts as trash
print("Classes:", "all" if TRASH_IDS is None else [model.names[i] for i in TRASH_IDS])
if SHOW:
    import cv2
cam = Picamera2()
cam.configure(cam.create_preview_configuration(main={"size": (W, H), "format": "RGB888"}))
cam.start()
try:                                  # IMX708 (Camera Module 3) has autofocus: keep it focusing
    from libcamera import controls
    cam.set_controls({"AfMode": controls.AfModeEnum.Continuous,
                      "AfSpeed": controls.AfSpeedEnum.Fast})
    print("Autofocus: continuous")
except Exception as e:
    print("Autofocus not available:", e)
time.sleep(1)
if GO and ser is not None:
    ser.write(b"G\n")                # arm the boat (after the slow model/camera start)

# ---- Detection thread: always works on the newest camera frame
latest = None                     # newest frame from the camera
lock = threading.Lock()
boxes = []                        # last detections: (x1, y1, x2, y2, name)
offset_f, size, last_seen = 0.0, 0, 0.0
det_fps = 0.0
running = True

def detect_loop():
    global boxes, offset_f, size, last_seen, det_fps
    t_prev = time.time()
    while running:
        with lock:
            frame = latest
        if frame is None:
            time.sleep(0.01); continue
        r = model(frame, conf=CONF, imgsz=IMGSZ, classes=TRASH_IDS, verbose=False)[0]
        found = []
        for b in r.boxes:
            x1, y1, x2, y2 = b.xyxy[0].tolist()
            found.append((x1, y1, x2, y2, model.names[int(b.cls)]))
        now = time.time()
        if found:                 # biggest box = probably the closest trash
            x1, y1, x2, y2, _ = max(found, key=lambda f: (f[2] - f[0]) * (f[3] - f[1]))
            off = ((x1 + x2) / 2 - W / 2) / (W / 2) * 100      # -100..100
            offset_f = off if now - last_seen > LOST_S else SMOOTH * offset_f + (1 - SMOOTH) * off
            size = int((x2 - x1) * (y2 - y1) * 100 / (W * H))
            last_seen = now
        boxes = found
        det_fps = 0.8 * det_fps + 0.2 / max(now - t_prev, 1e-3)
        t_prev = now

threading.Thread(target=detect_loop, daemon=True).start()

last_send = 0.0
last_msg = ""
cam_fps, t_cam = 0.0, time.time()
print("Running. Ctrl+C to stop.")

try:
    while True:
        frame = cam.capture_array()
        with lock:
            latest = frame.copy() if SHOW else frame   # window draws on frame, YOLO gets a clean copy
        now = time.time()
        cam_fps = 0.9 * cam_fps + 0.1 / max(now - t_cam, 1e-3)
        t_cam = now

        if now - last_send >= 1 / SEND_HZ:
            last_send = now
            if now - last_seen <= LOST_S:
                msg = f"T,{int(offset_f)},{size},{det_fps:.1f}\n"   # 4th field: detection fps (boat slows when low)
            else:
                msg = f"N,{det_fps:.1f}\n"
            if ser is None and now - last_retry > 3:      # ESP32 plugged in later?
                last_retry = now
                try:
                    ser = open_serial()
                    print("ESP32 connected on", PORT)
                    if GO: ser.write(b"G\n")
                except serial.SerialException:
                    pass
            if ser is not None:
                try:
                    ser.write(msg.encode())
                    for line in ser.read(ser.in_waiting or 0).decode(errors="ignore").splitlines():
                        if line.strip():
                            print("ESP:", line.strip())   # debug lines from the ESP32
                except (serial.SerialException, OSError):
                    print("Serial lost, will retry...")
                    try: ser.close()
                    except Exception: pass
                    ser = None
            if msg != last_msg:                           # print only changes (printing is slow)
                print(f"PI : {msg.strip():14s} cam {cam_fps:4.1f} fps | yolo {det_fps:4.1f} fps")
                last_msg = msg

        if SHOW:
            for x1, y1, x2, y2, name in boxes:
                cv2.rectangle(frame, (int(x1), int(y1)), (int(x2), int(y2)), (0, 0, 255), 2)
                cv2.putText(frame, name, (int(x1), int(y1) - 5), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 0, 255), 1)
            cv2.line(frame, (W // 2, 0), (W // 2, H), (255, 255, 0), 1)
            cv2.putText(frame, f"cam {cam_fps:.0f} fps  yolo {det_fps:.1f} fps", (8, 20),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2)
            cv2.imshow("RiverGuard", frame)
            if cv2.waitKey(1) & 0xFF == ord("q"):
                break
except KeyboardInterrupt:
    pass
finally:
    running = False
    try:
        if ser is not None: ser.write(b"S\n")   # disarm on exit
    except Exception: pass
    cam.stop()
