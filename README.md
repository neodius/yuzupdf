# YuzuPDF

![A DD Form 2875 signed in block 11 with YuzuPDF](docs/screenshot.png)

Create, view, fill, edit, and digitally sign PDFs, on Linux, with your CAC
or PIV card.

YuzuPDF makes new PDFs (blank, from pictures, or several PDFs combined),
opens any PDF that Poppler can (PDF 1.0 through 2.0, encrypted, PDF/A,
linearized), fills AcroForm fields, adds highlights, notes, text, ink, and
shapes, deletes, rotates, moves, inserts, duplicates, extracts, and splits
pages, adds watermarks, headers and footers, page numbers, and Bates numbers,
recognizes the text of scans, protects with passwords, shrinks, flattens, and
prints, and signs with the smart card in your reader. Signatures are standard `adbe.pkcs7.detached` signatures, the
kind Acrobat makes with a CAC, and they verify in Acrobat, Okular, and
`pdfsig`. The original file is never modified: every change goes to a working
copy, and saving writes it where you choose.

**XFA forms:** both kinds of Adobe XFA form can be filled.

- *Static XFA* (most DD, SF, and other government forms) fills like any
  other form. YuzuPDF also writes the values into Adobe's own copy of the
  form data, so Acrobat shows them.
- *Dynamic XFA* (forms that elsewhere show "Please wait...") is laid out,
  drawn, and filled by PDFium's XFA engine, bundled with YuzuPDF (the build
  pinned in `deps/pdfium.json`). Click a field to type, Tab between fields,
  click away to finish; the form's own scripts run as in Acrobat. A
  signature goes into the form's own signature fields (block 11 of a DD
  2875, say), into the AcroForm field named by its SOM path the way
  Acrobat signs them, and shows in its box. Annotations and page changes
  aren't available on dynamic forms, since Acrobat redraws those pages
  from the form.

Either way, YuzuPDF removes the Reader "extended features" stamp that any
edit breaks, so Acrobat doesn't warn about it.

**Not supported:** editing a page's existing text and images in place.

## Signing with a CAC or PIV card

Plug in a reader, insert your card, and press **Space**. Once the PIN is accepted and the signature is in the document, Save As opens so you can keep the signed copy. YuzuPDF signs the
next empty signature field, or lets you place a new signature by dragging
out its box. Pick the certificate (the *PIV Authentication* one, issued by a DOD ID CA,
is chosen for you, as DoD guidance says; YuzuPDF remembers what you pick), optionally a reason and location, and enter your PIN.

What it needs (see [Requirements](#requirements) for package names):

- `pcscd` running: `sudo systemctl enable --now pcscd.socket`
- OpenSC and a CCID reader driver

YuzuPDF keeps its own NSS certificate database in `~/.local/share/yuzupdf/nssdb`
with OpenSC and the system trust store registered, so it never touches your
browser's. Signatures made by others show **Signature intact, signer not
verified** until the issuer's roots are trusted on this machine. For DoD
signatures, install the DoD PKI root certificates (from DISA's PKI/PKE site)
into the system store with `sudo trust anchor --store <cert>`.

### How a signature looks

Under **Sign**, pick **Card** or **Plain**, and a look:

- **Standard**: your name and the signing details, as Acrobat draws a CAC
  signature (card only).
- **Typed**: your name in one of three handwriting fonts (Dancing Script,
  Great Vibes, Caveat; bundled, open-licensed).
- **Drawn**: drawn with the mouse, touchpad, or a pen.
- **Image**: a photo or scan of your signature; a white background can be
  made transparent.

**Set up…** makes the typed, drawn, or image signature once; YuzuPDF keeps it
in `~/.local/share/yuzupdf/signature/` (readable only by you) for every
signature after, until you change it or press **Forget**.

A **Card** signature with a typed, drawn, or image look is still a full
digital signature, signed with your card and PIN; the look is drawn beside
the "Digitally signed by" details. A **Plain** signature needs no card: it
puts just the picture of your signature on the page, like Acrobat's Fill &
Sign. It isn't a digital signature and proves nothing about who added it, so
use the card when the form needs a real one. A plain signature can be
selected and deleted like any annotation.

Signing a document that's already signed adds the new signature after the
old ones, so they stay valid, and the same goes for filling or annotating it
afterwards. Readers then report those changes as made after signing.

### Clearing signatures

Right-click a signature, on the page or in the Signatures panel (`G`), and
pick **Clear signature**, as in Acrobat: the signature and its look are taken
out and the field is left empty to sign again. **Remove signature field**
takes the field away too. **Clear all** (under **Sign**, and in the
Signatures panel) clears every one at once.

Clearing is appended to the file, like signing, so signatures made before
the one cleared stay valid; ones made after it report a change after
signing. Like every edit, it's only in the window until you save, and Back
(`Ctrl+Z`) puts it back. Plain signatures are pictures, not digital
signatures: select one and press `Del`.

## Moving, resizing, and turning what you've placed

With **Select** (`V`), click a text box, drawing, rectangle, ellipse, line,
arrow, plain signature, or sticky note, or the watermark, and it gets a
frame:

- drag inside it to **move** it;
- drag a corner to **resize** it (the opposite corner stays put; hold
  Shift to keep its shape, which pictures and the watermark always do);
- drag the round handle above it to **turn** it to any angle (Shift snaps
  to 15°), or use **Turn left** / **Turn right** for a quarter turn.

A text box is laid out again at its new size rather than stretched. A sticky
note only moves, and highlights stay with their text, as in Acrobat. `Del`
removes what's selected; double-clicking the watermark opens its settings.
Turning uses the PDF's own appearance matrix (as Acrobat does for stamps),
so turned objects look the same in other readers. The watermark is one
setting for the whole document: moving, sizing, or turning it on one page
does it on every page it's on.

## Creating PDFs

**New** (`Ctrl+N`, in the yuzu menu, or on the start screen) makes:

- **Blank pages** in Letter, Legal, Tabloid, Executive, A3, A4, or A5,
  portrait or landscape (Letter or A4 by default, by your locale);
- **From pictures**: PNG, JPEG, TIFF, WebP, or BMP, one to a page, fit on the
  paper (turned to suit each picture) or at the picture's own size;
- **Combine PDFs**: the files one after another, in the order you pick them.
  The first file's form fields, outline, and properties come along.

A new PDF opens untitled; **Save** asks where it goes.

## Pages and the Edit tools

Under **Pages** (`P`), besides rotating, moving, inserting, and deleting:
**Blank page** (`Ctrl+B`) after this one, the size of this one;
**Duplicate**; **Extract…** pages (`1-3, 5, 8-z`) to a new PDF; and
**Split…** into a PDF every so many pages, in a folder you choose. The page
thumbnails' right-click menu has these too.

Under **Edit** (`E`):

- **Watermark…**: text across the page, any color and opacity, diagonal,
  level, or up the side, over or behind the page's content.
- **Header & footer…**: text in six places around the margins, with
  `{page}`, `{pages}`, `{date}`, `{file}`, and `{bates}` filled in per page.
  Page numbers are `Page {page} of {pages}`.
- **Bates…**: Bates numbers (prefix, start, digits) in the corner, for legal
  productions.
- **Recognize text**: reads scanned pages with Tesseract and puts an
  invisible text layer under them, so they can be searched, selected, and
  copied. Pages that already have text are left alone. Needs `tesseract` and
  a language (`tesseract-data-eng` on Arch).
- **Flatten**: comments, shapes, and filled-in fields become part of the
  page and can no longer be changed.
- **Reduce size**: repacks the file; with Ghostscript installed, also
  resamples pictures to 150 dpi (not on forms or protected files, which it
  would harm). You're told the before and after sizes.
- **Protect…**: a password to open (AES-256), and whether printing,
  copying, comments and forms, and changes are allowed, with an optional
  password to lift those restrictions. On a protected PDF it's **Remove
  password**.
- **Properties…**: title, author, subject, and keywords, and what the file
  is.

Marks like watermarks, headers, and Bates numbers are drawn into the pages
(as Acrobat's are), not added as comments. YuzuPDF tags each one in the
file, so opening **Watermark…**, **Header & footer…**, or **Bates…** again
shows the one on the document with its settings: **Update** replaces it
(adding one where there's one already replaces it too), and **Remove** takes
it off, leaving the page exactly as it was. A watermark behind the page's
content is refused when the page has a solid background that would hide it. They, flattening, recognizing
text, reducing the size, and protecting rewrite the whole file, so on a
signed document they're refused: do them before signing.

**Draw** (`D`) has a pen, rectangles, ellipses, lines, and arrows. The yuzu
menu also has **Print…** (`Ctrl+P`, through CUPS), **Export text…**, and
**Export pages as pictures…** (PNG, 150 dpi).

## The window

The actions run down the left side (the chevron at the top shows their
names). Picking one shows its options along the top: highlight, underline,
or strikeout and their colors; note, ink, and text colors, ink width, and
text size; signing; page operations; the Edit tools; find and zoom. The yuzu
at the top left is the menu: Back and Forward (undo and redo), New, Open,
Combine, Save, Save As, Print, Export, Protect, Properties, Update, About,
and Exit. It's there on the start page too.

## Shortcuts

| Key | Action |
| --- | --- |
| `F10` | The yuzu menu |
| `Space` | Sign the next empty signature field, or place a new signature |
| `S` | Sign, placing a signature in the box you drag out |
| `Enter` | (placing a signature) Put it in the middle of the page |
| `G` | Signatures panel |
| `V` / `Esc` | Select: fill forms, select annotations |
| `Tab` / `Shift+Tab` | Next / previous form field (`Enter` toggles checkboxes and opens choices) |
| `H` | Highlight: click a word or drag over text (or underline, strikeout) |
| `N` | Sticky note |
| `T` | Text box |
| `D` | Draw: pen, rectangle, ellipse, line, arrow |
| `E` | Edit: watermark, header & footer, Bates, recognize text, flatten, reduce size, protect, properties |
| `P` | Pages: thumbnails (right-click one for page operations), rotate, move, insert, delete |
| `F` / `Ctrl+F` / `/` | View: find text (`Enter`, `Shift+Enter` for next and previous) and zoom |
| `Del` | Delete the selected annotation |
| `Ctrl+N` | New PDF: blank, from pictures, or combined |
| `Ctrl+O` | Open a PDF (or drop one on the window) |
| `Ctrl+P` | Print |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save as |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Back / Forward (undo and redo every edit, page change, and signature) |
| `J` `K` / `PgDn` `PgUp` / `Home` `End` | Scroll / next and previous page / first and last page |
| `+` `-` `0` `9` / `Ctrl`+wheel | Zoom in, out, fit width, fit page |
| `R` / `Shift+R` | Rotate the page right / left |
| `Alt+Up` / `Alt+Down` | Move the page up / down |
| `Ctrl+I` | Insert a PDF after this page |
| `Ctrl+B` | Insert a blank page after this page |
| `Ctrl+Del` | Delete this page |
| `U` | Updates |
| `?` | Show every shortcut |
| `Q` | Quit (asks first when there are unsaved changes) |

## Command line

Every command takes `--json`, exits 0 or 1, and writes errors to stderr.
Inputs are never modified.

```sh
yuzupdf info form.pdf                    # pages, version, fields and their values, signatures
yuzupdf fill form.pdf out.pdf "Name=Doe, Jane Q" "Certify=yes" "Station=Fort Example"
yuzupdf pages in.pdf out.pdf --delete 2,5      # or --rotate 3:90, --move 4:1, --insert other.pdf:2
yuzupdf verify signed.pdf                # exit 1 unless every signature is valid
yuzupdf certs                            # card reader state and signing certificates
yuzupdf sign in.pdf out.pdf --pin-stdin --field RequesterSignature --reason "I approve this document"
yuzupdf sign in.pdf out.pdf --pin-stdin --page 2 --rect 300,640,216,72 --look drawn   # your saved look
yuzupdf sign dd2875.pdf out.pdf --pin-stdin --field userSig   # a dynamic XFA form's field (see yuzupdf info)
yuzupdf skill install                    # teach coding agents these commands

yuzupdf new blank.pdf --paper a4 --landscape --pages 3
yuzupdf images scan.pdf page1.jpg page2.jpg --paper letter   # or --paper fit
yuzupdf combine all.pdf a.pdf b.pdf c.pdf
yuzupdf extract in.pdf out.pdf --pages 1-3,5
yuzupdf split in.pdf parts/ --every 2
yuzupdf watermark in.pdf out.pdf --text DRAFT --opacity 0.2
yuzupdf stamp in.pdf out.pdf --bottom-center "Page {page} of {pages}" --bottom-right "{bates}" --bates-prefix ABC
printf 'open-pw\nadmin-pw\n' | yuzupdf protect in.pdf out.pdf --passwords-stdin --no-print
yuzupdf unprotect in.pdf out.pdf --password-stdin
yuzupdf compress in.pdf out.pdf --images
yuzupdf flatten in.pdf out.pdf
yuzupdf ocr scan.pdf searchable.pdf --lang eng
yuzupdf marks out.pdf                    # what watermark, header/footer, Bates numbers it has
yuzupdf unmark out.pdf clean.pdf --kind watermark
yuzupdf props in.pdf out.pdf --title "Leave request" --author "Doe, Jane"
yuzupdf text in.pdf --pages 2
yuzupdf unsign signed.pdf out.pdf --field RequesterSignature   # all signatures without --field
```

The PIN is only ever read from stdin. `--password-stdin` opens encrypted PDFs.

## Updating

YuzuPDF is built from this checkout against the libraries on your system,
with its own copy of PDFium, so three things can move under it: your
changes and commits on GitHub, a new PDFium release, and your distribution
upgrading Poppler, NSS, or Qt (which it links directly, so those need a rebuild).

```sh
bin/update            # (Arch) pull, move PDFium to its newest release, rebuild, test, package, install
bin/update --check    # just report what's out of date (exit 10 when something is)
```

`bin/update` verifies a new PDFium against the SHA-256 GitHub publishes,
rolls it back if the tests fail, and installs nothing unless every test
passes. It only fast-forwards from GitHub; if you have local commits that
GitHub doesn't, it stops and leaves merging to you. Uncommitted changes are
built in. Packaging and installing use `makepkg` and `pacman`, so
`bin/update` is for Arch-based systems; elsewhere, `git pull` and run
`bin/build` again after updates.

In the app, **Update** (or `U`) shows what this build has against what's
out now and opens `bin/update` in a terminal; a dot on it means something
is out of date. `yuzupdf --version` prints what it was built with. You're
also told without opening it, when installed with `bin/install`:

- after a pacman upgrade of Poppler, NSS, or Qt, a desktop notification
  says YuzuPDF needs a rebuild (a pacman hook);
- once a day, `yuzupdf-update-check.timer` checks GitHub and PDFium and
  notifies with an **Update now** button. It's enabled for every user from
  their next login; start it now with
  `systemctl --user start yuzupdf-update-check.timer`.

## Requirements

YuzuPDF needs Qt 6 (Base, Declarative, SVG, and Wayland), Poppler's Qt 6
bindings, NSS and its tools (`certutil`, `modutil`), qpdf, OpenSC, pcsc-lite,
the CCID driver, and xdg-desktop-portal; to build, a C++ compiler, make,
curl, and Python. Optional: Tesseract and a language for it (recognizing
text), Ghostscript (shrinking pictures), and CUPS (printing). On common
distributions:

```sh
# Arch and derivatives
sudo pacman -S --needed qt6-base qt6-declarative qt6-svg qt6-wayland poppler-qt6 nss qpdf opensc pcsclite ccid xdg-desktop-portal gcc make curl python
sudo pacman -S --needed tesseract tesseract-data-eng ghostscript cups   # optional
```

```sh
# Fedora
sudo dnf install qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel qt6-qtwayland poppler-qt6-devel nss-devel nss-tools qpdf opensc pcsc-lite pcsc-lite-ccid xdg-desktop-portal gcc-c++ make curl python3
```

```sh
# Debian and Ubuntu
sudo apt install qt6-base-dev qt6-declarative-dev qt6-svg-dev qt6-wayland libpoppler-qt6-dev libnss3-dev libnss3-tools qpdf opensc pcscd libccid xdg-desktop-portal build-essential curl python3
```

Package names vary between releases; the list above is what to look for.

## Building

```sh
bin/build      # fetches the pinned PDFium, then qmake6 + make into build/yuzupdf
bin/test       # the Qt Test suite, offscreen; signs with a throwaway NSS certificate
bin/install    # (Arch) makepkg -fsi, so YuzuPDF shows up in the app launcher
```

On other distributions, run `build/yuzupdf` straight from the checkout; it
finds its bundled PDFium in `third_party/pdfium/lib`. To add it to your app
launcher, copy `pkgbuild/yuzupdf.desktop` to `~/.local/share/applications/`
and point its `Exec=` at `build/yuzupdf`.

On Omarchy, YuzuPDF follows the current theme and language; elsewhere it
uses its default look, in English.

`tests/make_fixture.py` regenerates the sample form in `tests/fixtures/`.

## License

MIT. See [LICENSE](LICENSE).
