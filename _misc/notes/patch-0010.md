## Patch 0010 (19/11/2026): README of the repository

`patches/0010-readme.patch` adds to the repository's `README.md` the section "LV-WR01M support and improvements": hardware, stability (thread stacks, TCP corruption over Wi-Fi, watchdogs, configuration backup), Wi-Fi uplink (MAT), network and security, web page (including the traffic history), firmware update over HTTP with curl and `-H "Expect:"`, build fixes. Documentation only: no firmware rebuild needed (3.4.3 stays current). Checked: the whole set 0001-0010 applies with `git apply` on commit `3e0ff01`.

