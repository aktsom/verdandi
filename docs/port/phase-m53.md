# M53 step B: the ASIO trademark line (Windows; Linux and macOS code unchanged)

Approach: the owner agreed to show Steinberg's attribution line, "ASIO is a registered trademark of Steinberg Media Technologies GmbH", wherever the ASIO build is described.

- **Where:** `windows/pack/ASIO-NOTICE.txt` (zip root and `licenses\`), `docs/port/DEPS.md`, `docs/port/asio-licence.md`, `DECISIONS.md` (gate G), `windows/README.md`, the release notes (`windows/ci/release-notes.sh`), and the Windows AUDIO page.
- **AUDIO page:** the line is 66 characters, longer than the two-line info area (124 px per line). On the DRIVER row of the ASIO build the info area shows the row's help and, in turn (10 ticks each, as the status line does), the trademark line two lines at a time (`m.info_lines_at`, `m.TRADEMARK`). Other rows and the normal (no ASIO) build show nothing new. The row's own text, when it is cut, still takes the info area as before.
- **Not done:** no logo (it would need Steinberg's artwork and Usage Guidelines). No licence claim: "version 3 only" vs "or later" and whether the trademark rule applies under the open-source option stay unverified (Steinberg's pages are blocked from the sandbox).
- **Test:** scenario 7 of `linux/tests/audio_asio_page_test.lua` (the whole line comes round, each page fits 124 px with the real font, other rows none, normal build none). Without the change: `docs/port/phase-m53-without.txt`.
- **Linux tag:** not needed; no Linux code changed (the AUDIO page file is Windows only).
