---
name: yuzupdf
description: Read, fill, rearrange, verify, and CAC/PIV-sign PDF files from the command line with yuzupdf. Use when asked to fill a PDF form, list its fields, check or verify PDF signatures, sign a PDF with a smart card (CAC, PIV), or delete, rotate, move, or insert PDF pages.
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
- For anything visual (annotating, placing a stamp by eye), open the app:
  `yuzupdf open FILE`.
