# Official runtime redistribution

The default package uses Codex app-server 0.172.0 from upstream source
`3d86e43b075adeba2193ec5c22ac92f55afd82e6`. The release target and archive SHA-256 for Linux x86-64,
macOS arm64 and Windows x86-64 are pinned in `tools/deps/assistant-runtime/recipe.yaml`.
The package preserves the app-server, exec-server, code-mode host, ripgrep and all platform helpers
with their upstream paths, permissions and executable bytes. The official archives no longer carry zsh.

Corresponding source and notices:

- Codex, the exec-server and the code-mode host use the [release source](https://github.com/openai/codex/tree/3d86e43b075adeba2193ec5c22ac92f55afd82e6/codex-rs). `LICENSE` and `NOTICE` match that revision.
- Ripgrep reports version 15.2.0 on the Linux asset. `ripgrep-LICENSE-MIT` and `ripgrep-COPYING` cover the [published release](https://github.com/BurntSushi/ripgrep/tree/15.2.0).
- Linux ships the [vendored bubblewrap source](https://github.com/openai/codex/tree/3d86e43b075adeba2193ec5c22ac92f55afd82e6/codex-rs/vendor/bubblewrap). `bubblewrap-COPYING` matches that revision.
- The release's Cargo lock resolves `v8` 152.2.0. `rusty-v8-LICENSE-MIT` matches [the Rust bindings](https://github.com/denoland/rusty_v8/tree/v152.2.0) and `v8-LICENSE` matches [their V8 submodule](https://github.com/denoland/v8/tree/c4ca1eccb90c5464d826b7713dc27178a53b0cfe).
- The lock resolves `deno_core_icudata` 0.78.0. The published crate has SHA-256 `b963d2d79672b4c379e4511acccd27bb35b4c1b32a93f596d52ff14a064293bc`, source commit `9adfc1019ed4fce2e873c8bc7aebec09928010c8`, and ICU data blob `9655a2e17f08c56d6dbbc47f6e52e3fd3ef2436e`. Those data bytes match [the V8 ICU input](https://chromium.googlesource.com/chromium/deps/icu/+/d578f2e8b7bd5938e21cfb6bf15c079e0aa5b738/common/icudtl.dat). `icu-LICENSE` carries the terms from that revision.

The opt-in dedicated development runtime is still bound to Codex 0.162.1 source
`092d3acd6bec3e3a14bdc7e7a2810ab628ab759d` and `tools/assistant-runtime/edi-app-server.patch`.
Its upstream package includes the [patched zsh helper](https://github.com/openai/codex/blob/092d3acd6bec3e3a14bdc7e7a2810ab628ab759d/.github/scripts/build-zsh-release-artifact.sh)
from zsh commit `77045ef899e53b9598bebc5a41db93a548a40ca6`. `zsh-LICENCE` covers that helper and
`icu-0.77-LICENSE` covers its older ICU input at `ee5f27adc28bd3f15b2c293f726d14d2e336cbd5`.

Actual installer signing, notarization, full binary-transitive attribution and corresponding-source delivery
are checked separately for distribution. A Linux binary release must deliver the matching bubblewrap source
and the selected Codex source and build inputs, or provide a verified applicable source-download arrangement.
