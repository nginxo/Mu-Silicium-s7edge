r"""Visualizzatore webcam con indicatore di acquisizione.

Tiene aperta la webcam (puo' aprirla un solo programma alla volta) e mostra il video dal vivo.
Il rettangolo verde e' la zona che viene salvata nelle foto (crop 700x900 a x=600,y=60).

Per chiedere una foto (lo fa Claude): scrivere il percorso di destinazione in snap.req nella cartella
del programma, oppure usare  .\snap.ps1 -Out percorso.jpg . Il visualizzatore salva la foto, mostra un
lampo bianco e la scritta ACQUISIZIONE, poi cancella snap.req.

Tasti nella finestra: S = foto manuale (cartella snaps\), Q o Esc = esci.
"""
import os, sys, time, cv2

HERE = os.path.dirname(os.path.abspath(__file__))
REQ = os.path.join(HERE, "snap.req")
SNAPS = os.path.join(HERE, "snaps")
CROP = (600, 60, 700, 900)  # x, y, w, h
NAME = "Trust 1080P Webcam"
os.makedirs(SNAPS, exist_ok=True)


def open_cam():
    for idx in range(4):
        cap = cv2.VideoCapture(idx, cv2.CAP_DSHOW)
        if cap.isOpened():
            cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1920)
            cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 1080)
            ok, f = cap.read()
            if ok:
                print(f"camera {idx}: {f.shape[1]}x{f.shape[0]}")
                return cap
            cap.release()
    return None


def save_crop(frame, path):
    x, y, w, h = CROP
    img = frame[y:y + h, x:x + w]
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    cv2.imwrite(path, img, [cv2.IMWRITE_JPEG_QUALITY, 92])


def main():
    cap = open_cam()
    if cap is None:
        print("Nessuna webcam trovata (e' aperta da un altro programma?)")
        return 1
    flash_until = 0.0
    last_msg, msg_until = "", 0.0
    while True:
        ok, frame = cap.read()
        if not ok:
            time.sleep(0.05)
            continue
        now = time.time()

        # richiesta di foto da Claude
        if os.path.exists(REQ):
            try:
                with open(REQ, "r", encoding="utf-8-sig") as f:
                    dest = f.read().strip()
                save_crop(frame, dest or os.path.join(SNAPS, time.strftime("%H%M%S") + ".jpg"))
                last_msg, msg_until, flash_until = "FOTO: " + os.path.basename(dest), now + 3, now + 0.35
                os.remove(REQ)
            except Exception as e:
                last_msg, msg_until = f"errore: {e}", now + 3
                print("errore", e, flush=True)
                try: os.remove(REQ)
                except OSError: pass

        view = frame.copy()
        x, y, w, h = CROP
        cv2.rectangle(view, (x, y), (x + w, y + h), (0, 255, 0), 3)
        if now < flash_until:
            view = cv2.addWeighted(view, 0.3, view * 0 + 255, 0.7, 0)
            cv2.putText(view, "ACQUISIZIONE", (40, 120), cv2.FONT_HERSHEY_SIMPLEX, 3, (0, 0, 255), 8)
        if now < msg_until:
            cv2.putText(view, last_msg, (40, 1040), cv2.FONT_HERSHEY_SIMPLEX, 1.4, (0, 255, 255), 4)
        view = cv2.resize(view, (960, 540))
        cv2.imshow("Webcam telefono (S = foto, Q = esci)", view)

        k = cv2.waitKey(1) & 0xFF
        if k in (ord("q"), 27):
            break
        if k == ord("s"):
            p = os.path.join(SNAPS, time.strftime("%H%M%S") + ".jpg")
            save_crop(frame, p)
            last_msg, msg_until, flash_until = "FOTO: " + os.path.basename(p), now + 3, now + 0.35
        if cv2.getWindowProperty("Webcam telefono (S = foto, Q = esci)", cv2.WND_PROP_VISIBLE) < 1:
            break
    cap.release()
    cv2.destroyAllWindows()
    return 0


if __name__ == "__main__":
    sys.exit(main())

