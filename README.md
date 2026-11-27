# Cacsign

![Cacsign filling and signing a form](docs/screenshot.png)

View, fill, annotate, and sign PDFs with your CAC or PIV card, on Omarchy.

Cacsign opens any PDF that Poppler can (PDF 1.0 through 2.0, encrypted,
PDF/A, linearized), fills AcroForm fields, adds highlights, notes, text, and
ink, deletes, rotates, moves, and inserts pages, and signs with the smart card
in your reader. Signatures are standard `adbe.pkcs7.detached` signatures, the
kind Acrobat makes with a CAC, and they verify in Acrobat, Okular, and
`pdfsig`. The original file is never modified: every change goes to a working
copy, and saving writes it where you choose.

**Not supported:** dynamic XFA forms (an Adobe-only format, deprecated in PDF
2.0) can't be filled; Cacsign says so and shows the pages as saved, which you
can still annotate and sign. Editing a page's existing text and images in place
isn't supported either.

## Signing with a CAC or PIV card

Plug in a reader, insert your card, and press **Space**. Once the PIN is accepted and the signature is in the document, Save As opens so you can keep the signed copy. Cacsign signs the
next empty signature field, or lets you place a new signature by clicking
where it goes. Pick the certificate (the *Digital Signature* one is chosen for
you), optionally a reason and location, and enter your PIN.

What it needs, all in Omarchy or one install away:

- `pcscd` running: `sudo systemctl enable --now pcscd.socket`
- OpenSC and a reader driver: `omarchy-pkg-add opensc ccid pcsclite`

Cacsign keeps its own NSS certificate database in `~/.local/share/cacsign/nssdb`
with OpenSC and the system trust store registered, so it never touches your
browser's. Signatures made by others show **Signature intact, signer not
verified** until the issuer's roots are trusted on this machine. For DoD
signatures, install the DoD PKI root certificates (from DISA's PKI/PKE site)
into the system store with `sudo trust anchor --store <cert>`.

Signing a document that's already signed adds the new signature after the
old ones, so they stay valid, and the same goes for filling or annotating it
afterwards. Readers then report those changes as made after signing.

## Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Sign the next empty signature field, or place a new signature |
| `S` | Signature tool: click or drag where it goes |
| `Enter` | (signature tool) Place the signature in the middle of the page |
| `G` | Signatures panel |
| `V` / `Esc` | Select tool: fill forms, select annotations |
| `Tab` / `Shift+Tab` | Next / previous form field (`Enter` toggles checkboxes and opens choices) |
| `H` | Highlight: click a word or drag over text |
| `N` | Sticky note |
| `T` | Text box |
| `D` | Draw |
| `Del` | Delete the selected annotation |
| `Ctrl+O` | Open a PDF (or drop one on the window) |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save as |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo (every edit, page change, and signature) |
| `Ctrl+F` / `/` | Find text (`Enter`, `Shift+Enter` for next and previous) |
| `J` `K` / `PgDn` `PgUp` / `Home` `End` | Scroll / next and previous page / first and last page |
| `+` `-` `0` / `Ctrl`+wheel | Zoom in, out, fit width |
| `R` / `Shift+R` | Rotate the page right / left |
| `Alt+Up` / `Alt+Down` | Move the page up / down |
| `Ctrl+I` | Insert a PDF after this page |
| `Ctrl+Del` | Delete this page |
| `B` | Show or hide thumbnails (right-click one for page operations) |
| `?` | Show every shortcut |
| `Q` | Quit (asks first when there are unsaved changes) |

## Command line

Every command takes `--json`, exits 0 or 1, and writes errors to stderr.
Inputs are never modified.

```sh
cacsign info form.pdf                    # pages, version, fields and their values, signatures
cacsign fill form.pdf out.pdf "Name=Doe, Jane Q" "Certify=yes" "Station=Fort Example"
cacsign pages in.pdf out.pdf --delete 2,5      # or --rotate 3:90, --move 4:1, --insert other.pdf:2
cacsign verify signed.pdf                # exit 1 unless every signature is valid
cacsign certs                            # card reader state and signing certificates
cacsign sign in.pdf out.pdf --pin-stdin --field RequesterSignature --reason "I approve this document"
cacsign skill install                    # teach coding agents these commands
```

The PIN is only ever read from stdin. `--password-stdin` opens encrypted PDFs.

## Building

```sh
bin/build      # qmake6 + make into build/cacsign
bin/test       # the Qt Test suite, offscreen; signs with a throwaway NSS certificate
bin/install    # makepkg -fsi, so Cacsign shows up in the app launcher
```

`tests/make_fixture.py` regenerates the sample form in `tests/fixtures/`.

## License

MIT. See [LICENSE](LICENSE).
