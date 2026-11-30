# YuzuPDF

![A DD Form 2875 signed in block 11 with YuzuPDF](docs/screenshot.png)

View, fill, annotate, and sign PDFs with your CAC or PIV card, on Linux.

YuzuPDF opens any PDF that Poppler can (PDF 1.0 through 2.0, encrypted,
PDF/A, linearized), fills AcroForm fields, adds highlights, notes, text, and
ink, deletes, rotates, moves, and inserts pages, and signs with the smart card
in your reader. Signatures are standard `adbe.pkcs7.detached` signatures, the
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

## The window

The actions run down the left side (the chevron at the top shows their
names). Picking one shows its options along the top: highlight, underline,
or strikeout and their colors; note, ink, and text colors, ink width, and
text size; signing; page operations; find and zoom. The yuzu at the top left
is the menu: Back and Forward (undo and redo), Open, Save, Save As, Update,
and Exit.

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
| `D` | Draw |
| `P` | Pages: thumbnails (right-click one for page operations), rotate, move, insert, delete |
| `F` / `Ctrl+F` / `/` | View: find text (`Enter`, `Shift+Enter` for next and previous) and zoom |
| `Del` | Delete the selected annotation |
| `Ctrl+O` | Open a PDF (or drop one on the window) |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save as |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Back / Forward (undo and redo every edit, page change, and signature) |
| `J` `K` / `PgDn` `PgUp` / `Home` `End` | Scroll / next and previous page / first and last page |
| `+` `-` `0` `9` / `Ctrl`+wheel | Zoom in, out, fit width, fit page |
| `R` / `Shift+R` | Rotate the page right / left |
| `Alt+Up` / `Alt+Down` | Move the page up / down |
| `Ctrl+I` | Insert a PDF after this page |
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
curl, and Python. On common distributions:

```sh
# Arch and derivatives
sudo pacman -S --needed qt6-base qt6-declarative qt6-svg qt6-wayland poppler-qt6 nss qpdf opensc pcsclite ccid xdg-desktop-portal gcc make curl python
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
