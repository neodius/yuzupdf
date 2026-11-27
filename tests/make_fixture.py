#!/usr/bin/env python3
"""Writes tests/fixtures/form.pdf: a two-page AcroForm with a text field, a
multiline field, a checkbox, a radio group, a choice, and an empty signature
field, laid out like a simple government form. Made-up content only."""
import sys

objs = {}
def obj(n, body): objs[n] = body

def stream(content):
    data = content.encode('latin-1')
    return b"<< /Length %d >>\nstream\n" % len(data) + data + b"\nendstream"

page1 = """BT /F1 18 Tf 72 740 Td (REQUEST FOR LEAVE OF ABSENCE) Tj ET
BT /F1 10 Tf 72 712 Td (Complete every field, then sign in block 6. Sample form for testing.) Tj ET
BT /F1 10 Tf 72 680 Td (1. NAME \\(Last, First, MI\\)) Tj ET
BT /F1 10 Tf 72 630 Td (2. JUSTIFICATION) Tj ET
BT /F1 10 Tf 72 540 Td (3. TYPE OF LEAVE) Tj ET
BT /F1 10 Tf 100 520 Td (Annual) Tj ET
BT /F1 10 Tf 200 520 Td (Sick) Tj ET
BT /F1 10 Tf 72 490 Td (4. DUTY STATION) Tj ET
BT /F1 10 Tf 72 450 Td (5. I certify the information above is correct) Tj ET
BT /F1 10 Tf 72 400 Td (6. SIGNATURE OF REQUESTER) Tj ET
0.6 G 72 300 m 540 300 l S
BT /F1 9 Tf 72 280 Td (The quick brown fox jumps over the lazy dog. Highlight me.) Tj ET
"""
page2 = """BT /F1 18 Tf 72 740 Td (PAGE TWO: CONTINUATION) Tj ET
BT /F1 11 Tf 72 700 Td (Remarks continue here. Lorem ipsum dolor sit amet.) Tj ET
"""

obj(1, b"<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [10 0 R 11 0 R 12 0 R 13 0 R 16 0 R 17 0 R] /NeedAppearances true /DA (/Helv 0 Tf 0 g) /DR << /Font << /Helv 5 0 R /ZaDb 8 0 R >> >> /SigFlags 0 >> >>")
obj(2, b"<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>")
obj(3, b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R /ZaDb 8 0 R >> >> /Contents 6 0 R /Annots [10 0 R 11 0 R 12 0 R 14 0 R 15 0 R 16 0 R 17 0 R] >>")
obj(4, b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> /Contents 7 0 R >>")
obj(5, b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>")
obj(8, b"<< /Type /Font /Subtype /Type1 /BaseFont /ZapfDingbats >>")
obj(6, stream(page1))
obj(7, stream(page2))
obj(10, b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (Name) /TU (Name) /Rect [72 650 400 672] /F 4 /P 3 0 R /DA (/Helv 11 Tf 0 g) /MK << /BG [0.93 0.95 1] >> >>")
obj(11, b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (Justification) /Ff 4096 /Rect [72 560 540 622] /F 4 /P 3 0 R /DA (/Helv 10 Tf 0 g) /MK << /BG [0.93 0.95 1] >> >>")
cb_on = stream("q 0 g BT /ZaDb 12 Tf 2 3 Td (4) Tj ET Q")
obj(20, cb_on)
obj(21, stream(""))
obj(12, b"<< /Type /Annot /Subtype /Widget /FT /Btn /T (Certify) /V /Off /AS /Off /Rect [330 446 344 460] /F 4 /P 3 0 R /DA (/ZaDb 0 Tf 0 g) /MK << /BG [0.93 0.95 1] /BC [0 0 0] /CA (4) >> /AP << /N << /Yes 20 0 R /Off 21 0 R >> >> >>")
obj(13, b"<< /FT /Btn /Ff 49152 /T (LeaveType) /V /Off /Kids [14 0 R 15 0 R] >>")
obj(22, stream("q 0 g 7 7 m 7 9.5 l 9.5 7 l h f BT /ZaDb 10 Tf 2 3 Td (l) Tj ET Q"))
obj(14, b"<< /Type /Annot /Subtype /Widget /Parent 13 0 R /AS /Off /Rect [84 517 96 529] /F 4 /P 3 0 R /MK << /BG [0.93 0.95 1] /BC [0 0 0] /CA (l) >> /AP << /N << /Annual 22 0 R /Off 21 0 R >> >> >>")
obj(15, b"<< /Type /Annot /Subtype /Widget /Parent 13 0 R /AS /Off /Rect [184 517 196 529] /F 4 /P 3 0 R /MK << /BG [0.93 0.95 1] /BC [0 0 0] /CA (l) >> /AP << /N << /Sick 22 0 R /Off 21 0 R >> >> >>")
obj(16, b"<< /Type /Annot /Subtype /Widget /FT /Ch /Ff 131072 /T (Station) /Opt [(Fort Example) (Example Naval Station) (Example Air Base)] /Rect [72 462 300 482] /F 4 /P 3 0 R /DA (/Helv 10 Tf 0 g) /MK << /BG [0.93 0.95 1] >> >>")
obj(17, b"<< /Type /Annot /Subtype /Widget /FT /Sig /T (RequesterSignature) /Rect [72 320 320 390] /F 4 /P 3 0 R /MK << /BG [0.93 0.95 1] >> >>")

out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
offsets = {}
for n in sorted(objs):
    offsets[n] = len(out)
    out += b"%d 0 obj\n" % n + objs[n] + b"\nendobj\n"
size = max(objs) + 1
xref = len(out)
out += b"xref\n0 %d\n" % size
out += b"0000000000 65535 f \n"
for n in range(1, size):
    out += (b"%010d 00000 n \n" % offsets[n]) if n in offsets else b"0000000000 65535 f \n"
out += b"trailer\n<< /Size %d /Root 1 0 R /Info << /Title (Sample leave request) /Producer (cacsign tests) >> >>\nstartxref\n%d\n%%%%EOF\n" % (size, xref)
open(sys.argv[1] if len(sys.argv) > 1 else "form.pdf", "wb").write(out)
