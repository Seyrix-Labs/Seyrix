# Monocypher 4.0.3

Vendored from the official `LoupVaillant/Monocypher` 4.0.3 tag, commit
`ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f`. The source is dual licensed under
BSD-2-Clause or CC0-1.0; notices are retained in the unmodified source files
and `LICENCE.md`.

Seyrix uses only the established Ed25519 signing/checking code and SHA-512
needed by `crypto_ed25519_check`. Production compilation uses function
sections and linker garbage collection so unrelated Monocypher functions do
not enter the kernel image. The upstream API requires fixed-size inputs; the
Seyrix wrapper validates the complete bounded frame before calling it.
