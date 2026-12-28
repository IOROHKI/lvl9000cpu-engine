# LVL 9000 CPU engine

This is the modified OpenSmash engine in LVL 9000 CPU. It includes the linked plugin and the source changes for Windows and Apple silicon Macs. The bots, their weights and training, the app host and the website are separate and remain private.

## What changed

- Send match state to a local bot process and receive controller inputs from it.
- Set up local matches, controller layouts and countdowns.
- Block online and LAN play while a bot plays so it cannot participate in other people’s matches.
- Add replay controls and local video and audio capture.
- Adjust graphics, sound, window handling and frame pacing.
- On Windows, use a consistent Vulkan overlay capacity and suppress a late opening movie that could cover a match with a black frame.

## Build

Start with Git and Python 3.10 or later. Run `python scripts/prepare.py windows engine` or `python3 scripts/prepare.py mac engine` from this directory. This checks out [OpenSmash-Ultimate v0.6.3](https://github.com/OpenSmash-Ultimate/OpenSmash-Ultimate/tree/8bf99afdf689aabbf8f2edef0643b0676fd99ae7), verifies the commit and applies the matching patch. Follow [BUILD.txt](BUILD.txt) for compiler requirements and commands.

The engine builds without game files. Playing requires your own copy of Super Smash Bros. Ultimate 13.0.5. No game files or keys are included.

## Windows release 0.2.23

Source tag `v0.2.23` covers Windows 0.2.23. Mac remains at `v0.2.22`. Its source and hashes are included here for convenience. These SHA-256 hashes identify the packaged engine files. Local builds are not byte-identical on Windows. See [build verification](VERIFICATION.md) for the results and the Windows 0.2.22 overlay difference.

| File | SHA-256 |
| --- | --- |
| Windows runtime archive | `e977377371792b01c57493f4ce60c3d1eb73fd09388bf6c75cb6b339bc3b6901` |
| Windows `avx2/ssbu.exe` | `b5a1477946be99c46c8b257a6ec05a151f1c4d0cdda825cecb8841431142253a` |
| Windows `x86-64-v2/ssbu.exe` | `80c8f7715e910c21dd9b2bfd200cce6c39c4455e075f8e2547227829ae957993` |
| Mac runtime archive | `a20ea081995abc669cb60e05d75c9df75a72726aa4b6bf2ca24b363f8e9b5faf` |
| Mac standalone `tf_bridge.dylib` | `a82b82ce14a4aab8bf9166cd84337366bba3dc08aca387455f94efd016a9b177` |

See [all Windows files](windows-files.sha256) and [all Mac objects](mac-objects.sha256). The Mac package ships objects that are linked locally.

## License

[GPL-3.0-or-later](LICENSE). See the [notices](NOTICE.md) and [third-party licenses](THIRD_PARTY_LICENSES.md). LVL 9000 CPU is independent of Nintendo and the OpenSmash project.
