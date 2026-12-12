#!/usr/bin/env python3
# qr.py foto.jpg : cerca e decodifica un QR code (es. quello della schermata blu di Windows), provando ingrandimenti e ritagli.
import sys, cv2
img = cv2.imread(sys.argv[1])
if img is None:
    sys.exit('immagine non leggibile')
det = cv2.QRCodeDetector()
tried = 0
for scale in (1, 2, 3, 4, 6):
    big = cv2.resize(img, None, fx=scale, fy=scale, interpolation=cv2.INTER_CUBIC)
    g = cv2.cvtColor(big, cv2.COLOR_BGR2GRAY)
    for name, im in (('grigio', g), ('otsu', cv2.threshold(g, 0, 255, cv2.THRESH_BINARY + cv2.THRESH_OTSU)[1]),
                     ('inv', 255 - cv2.threshold(g, 0, 255, cv2.THRESH_BINARY + cv2.THRESH_OTSU)[1])):
        tried += 1
        val, pts, _ = det.detectAndDecode(im)
        if val:
            print('QR (scala %d, %s): %s' % (scale, name, val))
            sys.exit(0)
print('nessun QR decodificato (%d tentativi)' % tried)
sys.exit(1)
