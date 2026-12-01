---
name: yuzupdf
description: Create, read, fill, rearrange, mark, protect, verify, and CAC/PIV-sign PDF files from the command line with yuzupdf. Use when asked to make a new PDF (blank, from pictures, combined), fill a PDF form, list its fields, check, verify, or clear PDF signatures, sign a PDF with a smart card (CAC, PIV), delete, rotate, move, insert, extract, or split pages, add a watermark, page numbers, or Bates numbers, OCR a scan, password-protect, compress, or flatten a PDF, or read or set its properties or text.
---

# yuzupdf

`yuzupdf` edits PDFs without a window. Every command takes `--json`, exits 0
on success and 1 on failure, and writes errors to stderr. Inputs are never
modified; results go to the OUT path, written atomically.

```sh
yuzupdf info FILE --json                 # pages, version, form fields (name, kind, value, choices), signatures
yuzupdf fill IN OUT "Name=Jane Doe" "Agree=yes" "State=Virginia"
yuzupdf pages IN OUT --delete 2,5        # or --rotate 3:90, --move 4:1, --insert other.pdf:2 (pages are 1-based)
yuzupdf verify FILE --json               # exit 1 unless every signature is valid
yuzupdf certs --json                     # reader/card state and signing certificates

yuzupdf new OUT [--paper letter|legal|tabloid|executive|a3|a4|a5] [--landscape] [--pages N]
yuzupdf images OUT PIC.jpg PIC2.png [--paper fit|letter|a4]   # one picture per page
yuzupdf combine OUT A.pdf B.pdf ...
yuzupdf extract IN OUT --pages 1-3,5      # z is the last page
yuzupdf split IN FOLDER [--every N]
yuzupdf watermark IN OUT --text DRAFT [--opacity 0.25] [--angle 45] [--color #E5484D] [--behind] [--pages ...]
yuzupdf stamp IN OUT --bottom-center "Page {page} of {pages}" [--top-right "{bates}" --bates-prefix ABC --bates-start 1]
yuzupdf marks FILE --json              # watermark, header/footer, Bates numbers on it, with their settings
yuzupdf unmark IN OUT [--kind watermark|headerFooter|bates]   # take them off (all without --kind)
yuzupdf compress IN OUT [--images]       # --images resamples pictures (needs Ghostscript)
yuzupdf flatten IN OUT                   # comments and fields become part of the page
yuzupdf ocr IN OUT [--lang eng]          # searchable text for scans (needs Tesseract)
yuzupdf props FILE --json                # title, author, pages, size...; props IN OUT --title T to set
yuzupdf text FILE [--pages 2]
yuzupdf unsign IN OUT [--field NAME] [--remove-field]   # clear signatures; all of them without --field
```

- Field names are the full names `info` prints. Checkboxes take yes/no; radio
  buttons and choices take one of the listed values.
- If `info` reports `"form": "xfa"`, the form is Adobe XFA and can't be filled
  here; say so.
- Signing needs the user's PIN, so **never sign on your own**. Ask the user to
  run it, or have them pipe the PIN in themselves:
  `yuzupdf sign IN OUT --pin-stdin [--field NAME | --page N --rect X,Y,W,H] [--look typed|drawn|image]`
  (the rect is in points from the page's top left). On a dynamic XFA form,
  `info` lists the form's own signature fields under `xfaSignatureFields`;
  `--field` takes one of those names, or just its last part (`userSig`).
  Never put a PIN in an argument, a file, or a log.
- Wrong PINs lock the card after a few tries; after one failure, stop and tell
  the user.
- Encrypted PDFs: add `--password-stdin` (when signing, the password is the
  second line of stdin, after the PIN).
- Passwords for `protect` come only from stdin (`--passwords-stdin`: the
  password to open, then the one to lift restrictions); ask the user for
  them and never put them in arguments or files.
- Watermarks, stamps, flattening, OCR, compressing, and protecting rewrite
  the file and break existing signatures; do them before signing. `unsign`
  is appended, so earlier signatures stay valid.
- Moving, resizing, or turning an annotation or the watermark is done in the
  window (Select, then drag its frame); `watermark` can place one with
  `--angle` and `--font-size`.
- For anything visual (annotating, placing a stamp by eye), open the app:
  `yuzupdf open FILE`.
