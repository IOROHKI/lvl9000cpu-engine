# LVL 9000 CPU engine

This is the modified OpenSmash engine in LVL 9000 CPU. It includes the linked plugin and the source changes for Windows and Apple silicon Macs. The bots, their weights and training, the app host and the website are separate and remain private.

## What changed

- Send match state to a local bot process and receive controller inputs from it.
- Set up local matches, controller layouts and countdowns.
- Block online and LAN play while a bot plays so it cannot participate in other people’s matches.
- Add replay controls and local video and audio capture.
- Adjust graphics, sound, window handling and frame pacing.

## Build

Start with Git and Python 3.10 or later. Run `python scripts/prepare.py windows engine` or `python3 scripts/prepare.py mac engine` from this directory. This checks out [OpenSmash-Ultimate v0.6.3](https://github.com/OpenSmash-Ultimate/OpenSmash-Ultimate/tree/8bf99afdf689aabbf8f2edef0643b0676fd99ae7), verifies the commit and applies the matching patch. Follow [BUILD.txt](BUILD.txt) for compiler requirements and commands.

The engine builds without game files. Playing requires your own copy of Super Smash Bros. Ultimate 13.0.5. No game files or keys are included.

## Release 0.2.22

Source tag `v0.2.22`. These SHA-256 hashes identify the packaged engine files. Local builds are not byte-identical on Windows. See [build verification](VERIFICATION.md) for the results and the Windows 0.2.22 overlay difference.

| File | SHA-256 |
| --- | --- |
| Windows runtime archive | `84625065fe4659f8ebd64bba76fc962853ab2e2e0ab338f5cbb7418f68f9de7f` |
| Windows `avx2/ssbu.exe` | `b7adea62253a5f3feff46a8490be300110c20e787253daa82e0d50133808d066` |
| Windows `x86-64-v2/ssbu.exe` | `299bfb5b9241550ab7466331730805514188069907328f1e4befb0469620e84b` |
| Mac runtime archive | `a20ea081995abc669cb60e05d75c9df75a72726aa4b6bf2ca24b363f8e9b5faf` |
| Mac standalone `tf_bridge.dylib` | `a82b82ce14a4aab8bf9166cd84337366bba3dc08aca387455f94efd016a9b177` |

See [all Windows files](windows-files.sha256) and [all Mac objects](mac-objects.sha256). The Mac package ships objects that are linked locally.

## License

[GPL-3.0-or-later](LICENSE). See the [notices](NOTICE.md) and [third-party licenses](THIRD_PARTY_LICENSES.md). LVL 9000 CPU is independent of Nintendo and the OpenSmash project.
