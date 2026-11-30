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
out += b"trailer\n<< /Size %d /Root 1 0 R /Info << /Title (Sample leave request) /Producer (yuzupdf tests) >> >>\nstartxref\n%d\n%%%%EOF\n" % (size, xref)
open(sys.argv[1] if len(sys.argv) > 1 else "form.pdf", "wb").write(out)


# --- XFA fixtures ----------------------------------------------------------
# xfa-static.pdf: an XFA form with real AcroForm fields named the way Adobe
# Designer names them (form1[0].page1[0].Name[0]), like DD and SF forms.
# xfa-dynamic.pdf: the same template with NeedsRendering and only a
# "Please wait" page, like dynamic forms from Adobe LiveCycle.

TEMPLATE = """<template xmlns="http://www.xfa.org/schema/xfa-template/3.3/">
<subform name="form1" layout="tb" locale="en_US" restoreState="auto">
 <pageSet><pageArea name="Page1" id="Page1"><contentArea x="18pt" y="18pt" w="576pt" h="756pt"/><medium stock="default" short="612pt" long="792pt"/></pageArea></pageSet>
 <subform name="page1" w="576pt" h="756pt">
  <field name="Name" x="0pt" y="0pt" w="300pt" h="24pt"><ui><textEdit/></ui><caption reserve="60pt"><value><text>Name</text></value></caption></field>
  <field name="When" x="0pt" y="36pt" w="300pt" h="24pt"><ui><picture>date{MM/DD/YYYY}</picture><dateTimeEdit/></ui><value><date/></value><format><picture>date{MM/DD/YYYY}</picture></format><caption reserve="60pt"><value><text>Date</text></value></caption></field>
  <field name="Agree" x="0pt" y="72pt" w="200pt" h="24pt"><ui><checkButton/></ui><items><integer>1</integer><integer>0</integer></items><caption reserve="60pt"><value><text>I agree</text></value></caption></field>
  <field name="Note" x="0pt" y="108pt" w="300pt" h="24pt"><ui><textEdit/></ui><bind match="none"/></field>
 </subform>
</subform>
</template>"""
# The dynamic form also has a signature field, like a DD 2875's blocks,
# which Acrobat signs into an AcroForm field named by its SOM path.
DYNAMIC_TEMPLATE = TEMPLATE.replace(
    """ </subform>
</subform>""",
    """  <field name="Approval" x="0pt" y="144pt" w="300pt" h="48pt"><ui><signature/></ui><caption reserve="12pt" placement="top"><value><text>Approval</text></value></caption></field>
 </subform>
</subform>""")
assert DYNAMIC_TEMPLATE != TEMPLATE
DATASETS = """<xfa:datasets xmlns:xfa="http://www.xfa.org/schema/xfa-data/1.0/"><xfa:data><form1><page1><Name/><When/><Agree>0</Agree></page1></form1></xfa:data></xfa:datasets>"""

def write_pdf(path, objs, extra_trailer=b""):
    out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}
    for n in sorted(objs):
        offsets[n] = len(out)
        out += b"%d 0 obj\n" % n + objs[n] + b"\nendobj\n"
    size = max(objs) + 1
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % size
    for n in range(1, size):
        out += (b"%010d 00000 n \n" % offsets[n]) if n in offsets else b"0000000000 65535 f \n"
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (size, xref)
    open(path, "wb").write(out)

CONFIG = """<config xmlns="http://www.xfa.org/schema/xci/3.0/">
<present><pdf><version>1.7</version><adobeExtensionLevel>8</adobeExtensionLevel><renderPolicy>client</renderPolicy><scriptModel>XFA</scriptModel><interactive>1</interactive></pdf><xdp><packets>*</packets></xdp><destination>pdf</destination></present>
<acrobat><acrobat7><dynamicRender>%s</dynamicRender></acrobat7></acrobat>
</config>"""
LOCALES = """<localeSet xmlns="http://www.xfa.org/schema/xfa-locale-set/2.7/"><locale name="en_US" desc="English (United States)">
<calendarSymbols name="gregorian"><monthNames><month>January</month><month>February</month><month>March</month><month>April</month><month>May</month><month>June</month><month>July</month><month>August</month><month>September</month><month>October</month><month>November</month><month>December</month></monthNames>
<monthNames abbr="1"><month>Jan</month><month>Feb</month><month>Mar</month><month>Apr</month><month>May</month><month>Jun</month><month>Jul</month><month>Aug</month><month>Sep</month><month>Oct</month><month>Nov</month><month>Dec</month></monthNames>
<dayNames><day>Sunday</day><day>Monday</day><day>Tuesday</day><day>Wednesday</day><day>Thursday</day><day>Friday</day><day>Saturday</day></dayNames>
<dayNames abbr="1"><day>Sun</day><day>Mon</day><day>Tue</day><day>Wed</day><day>Thu</day><day>Fri</day><day>Sat</day></dayNames>
<meridiemNames><meridiem>AM</meridiem><meridiem>PM</meridiem></meridiemNames><eraNames><era>BC</era><era>AD</era></eraNames></calendarSymbols>
<datePatterns><datePattern name="full">EEEE, MMMM D, YYYY</datePattern><datePattern name="long">MMMM D, YYYY</datePattern><datePattern name="med">MMM D, YYYY</datePattern><datePattern name="short">M/D/YY</datePattern></datePatterns>
<timePatterns><timePattern name="full">h:MM:SS A Z</timePattern><timePattern name="long">h:MM:SS A Z</timePattern><timePattern name="med">h:MM:SS A</timePattern><timePattern name="short">h:MM A</timePattern></timePatterns>
<dateTimeSymbols>GyMdkHmsSEDFwWahKzZ</dateTimeSymbols>
<numberPatterns><numberPattern name="numeric">z,zz9.zzz</numberPattern><numberPattern name="currency">$z,zz9.99</numberPattern><numberPattern name="percent">z,zz9%</numberPattern></numberPatterns>
<numberSymbols><numberSymbol name="decimal">.</numberSymbol><numberSymbol name="grouping">,</numberSymbol><numberSymbol name="percent">%</numberSymbol><numberSymbol name="minus">-</numberSymbol><numberSymbol name="zero">0</numberSymbol></numberSymbols>
<currencySymbols><currencySymbol name="symbol">$</currencySymbol><currencySymbol name="isoname">USD</currencySymbol><currencySymbol name="decimal">.</currencySymbol></currencySymbols>
</locale></localeSet>"""

def xfa_fixture(path, dynamic):
    o = {}
    o[20] = stream('<xdp:xdp xmlns:xdp="http://ns.adobe.com/xdp/">')
    o[24] = stream(CONFIG % ("required" if dynamic else "forbidden"))
    o[21] = stream(DYNAMIC_TEMPLATE if dynamic else TEMPLATE)
    o[25] = stream(LOCALES)
    o[22] = stream(DATASETS)
    o[23] = stream('</xdp:xdp>')
    xfa = (b"/XFA [(preamble) 20 0 R (config) 24 0 R (template) 21 0 R (localeSet) 25 0 R "
           b"(datasets) 22 0 R (postamble) 23 0 R]")
    ext = b"/Extensions << /ADBE << /BaseVersion /1.7 /ExtensionLevel 8 >> >>"
    o[5] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>"
    o[8] = b"<< /Type /Font /Subtype /Type1 /BaseFont /ZapfDingbats >>"
    if dynamic:
        o[1] = b"<< /Type /Catalog /Pages 2 0 R /NeedsRendering true " + ext + b" /AcroForm << " + xfa + b" >> >>"
        o[6] = stream("BT /F1 14 Tf 72 700 Td (Please wait... this form needs an XFA viewer.) Tj ET")
        o[3] = b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> /Contents 6 0 R >>"
    else:
        o[1] = b"<< /Type /Catalog /Pages 2 0 R " + ext + b" /AcroForm << /Fields [30 0 R] /DA (/Helv 0 Tf 0 g) /DR << /Font << /Helv 5 0 R /ZaDb 8 0 R >> >> " + xfa + b" >> >>"
        o[6] = stream("BT /F1 11 Tf 36 740 Td (Name) Tj 0 -30 Td (Date) Tj 0 -30 Td (I agree) Tj 0 -30 Td (Note) Tj ET")
        o[3] = b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R /ZaDb 8 0 R >> >> /Contents 6 0 R /Annots [33 0 R 34 0 R 35 0 R 36 0 R] >>"
        # form1[0] > page1[0] > fields, as Designer writes them.
        o[30] = b"<< /T (form1[0]) /Kids [31 0 R] >>"
        o[31] = b"<< /T (page1[0]) /Parent 30 0 R /Kids [33 0 R 34 0 R 35 0 R 36 0 R] >>"
        o[40] = stream("q 0 g BT /ZaDb 10 Tf 1 2 Td (4) Tj ET Q"); o[41] = stream("")
        o[33] = b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (Name[0]) /Parent 31 0 R /Rect [100 732 400 752] /F 4 /P 3 0 R /DA (/Helv 10 Tf 0 g) >>"
        o[34] = b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (When[0]) /Parent 31 0 R /Rect [100 702 300 722] /F 4 /P 3 0 R /DA (/Helv 10 Tf 0 g) >>"
        o[35] = b"<< /Type /Annot /Subtype /Widget /FT /Btn /T (Agree[0]) /Parent 31 0 R /V /Off /AS /Off /Rect [100 672 114 686] /F 4 /P 3 0 R /AP << /N << /1 40 0 R /Off 41 0 R >> >> >>"
        o[36] = b"<< /Type /Annot /Subtype /Widget /FT /Tx /T (Note[0]) /Parent 31 0 R /Rect [100 642 400 662] /F 4 /P 3 0 R /DA (/Helv 10 Tf 0 g) >>"
    o[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
    write_pdf(path, o)

if __name__ == "__main__":
    import os
    here = os.path.dirname(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "form.pdf"))
    xfa_fixture(os.path.join(here, "xfa-static.pdf"), False)
    xfa_fixture(os.path.join(here, "xfa-dynamic.pdf"), True)
