"""Build the Windows engine only, using the OpenSmash runtime's DLL interface."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ORDER = """
debug_perf_session debug_profile debug_watchdog gpu gpu_aspect gpu_backend gpu_d3d11
gpu_display gpu_h264 gpu_host1x gpu_interp_probe gpu_menu gpu_motion gpu_news gpu_nvcache
gpu_overlay gpu_present gpu_queue gpu_renderer gpu_shader gpu_spirv gpu_texture gpu_vk
gpu_vk_landing gpu_vp9 gpu_vulkan gpu_watch gpu_window hle_album hle_applet hle_bench
hle_build_commit hle_config hle_detour hle_each_frame hle_env hle_fiber
hle_fighter_registry hle_fighter_src hle_fight_test hle_frame_rate hle_fs hle_hid
hle_hooks hle_init hle_input_seq hle_latency hle_libc hle_mastery_panel hle_mastery_tag
hle_mod_material hle_mod_refresh hle_mod_switch hle_movie hle_movie_skip hle_native_mods
hle_net hle_nv hle_offline hle_online hle_online_delay hle_online_elite hle_pad hle_padble
hle_padusb hle_paramconfig hle_pl hle_rb_core hle_rb_link hle_rb_map hle_rb_movie
hle_rb_net hle_rb_relay hle_rb_state hle_rb_wraps hle_ro hle_rollback_ring hle_rtld
hle_select_screen hle_setjmp hle_settings hle_skyline hle_smooth hle_tf_bridge hle_tf_glue
hle_tf_guard hle_tf_join hle_tf_layout hle_tf_match hle_tf_match_core hle_tf_obs
hle_tf_window hle_unwind host ipc ipc_audio ipc_mii ipc_mm ipc_opus ipc_vi kernel
net_discord net_discord_core net_mastery_tag net_nex_core net_nex_match net_nex_ranked
net_region net_relay net_results net_yuzu net_yuzu_wire cpu_check hle_table kind_room
tex_decode game_funcs icon tf_zstd tf_player_ui tf_replay_cam tf_replay_preview
tf_client_film_win
""".split()


def resource(cc, path):
    # Same manifest as OpenSmash, with the application's icon.
    def entry(kind, name, data, flags, language):
        head = struct.pack("<IIHHHHIHHII", len(data), 32, 65535, kind, 65535,
                           name, 0, flags, language, 0, 0)
        return head + data + bytes(-len(data) % 4)
    icons = cc._icon_resources(str(HERE / "icon.ico"))
    if not icons:
        raise ValueError("Invalid icon.ico")
    path.write_bytes(entry(0, 0, b"", 0, 0) +
                     entry(24, 1, cc.MANIFEST, 0x1030, 0x409) + icons)


def generate(runtime, out, game_dll):
    # Adapted from OpenSmash tools/recomp.py (GPL-3.0-or-later).
    names = sorted({name for src in runtime.glob("*.c")
                    for name in re.findall(r"^HLE\((\w+)\)", src.read_text(encoding="utf8"), re.M)})
    table = ('#include "host.h"\n\n' +
             "".join(f"GuestFn hle_{n};\n" for n in names) +
             "const HleEntry hle_table[] = {\n" +
             "".join(f'    {{"{n}", hle_{n}}},\n' for n in names) +
             f"    {{0, 0}}\n}};\nconst u32 hle_count = {len(names)};\n")
    (out / "hle_table.c").write_text(table, encoding="utf8")
    # The standalone runtime has no game modules or plugin patches.
    (out / "kind_room.c").write_text("const int rt_main_kind_room = -0x1;\n")
    (out / game_dll.FUNCS).write_text(game_dll.funcs_text(str(runtime)), encoding="utf8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Patched OpenSmash tree")
    parser.add_argument("--isa", choices=["avx2", "x86-64-v2"], required=True)
    parser.add_argument("--jobs", type=int, default=1, help="Parallel codec compiles")
    args = parser.parse_args()
    root = args.source.resolve()
    runtime = root / "runtime"
    os.environ["SSBU_ISA"] = args.isa
    os.chdir(root)
    sys.path.insert(0, str(root / "tools"))
    import cc
    import codec_libs
    import game_dll

    if cc.ISA != args.isa or cc.EXTERNAL_LIBS or cc.HAVE_VKD3D:
        parser.error("Use a clean tree with the bundled codecs and Vulkan headers")
    if not cc.HAVE_VULKAN or len(cc.BUILT_CODECS) != 2:
        parser.error("Missing OpenSmash third-party sources")
    flags = [*cc.CFLAGS, "/D" + game_dll.DEFINE]
    if not cc.SDL3_DLL:
        inc = Path(cc.SDL3_DIR) / "include"
        if not (inc / "SDL3/SDL_gamepad.h").is_file():
            parser.error("Set SSBU_SDL3_DIR to the SDL3 development directory")
        flags += ["/DSSBU_HAVE_SDL3", "/I", str(inc)]
    out = root / "build" / args.isa
    out.mkdir(parents=True, exist_ok=True)
    generate(runtime, out, game_dll)
    inputs = []
    for name in ORDER:
        if name == "icon":
            target = out / "icon.res"
            resource(cc, target)
        else:
            source = runtime / (name + ".c")
            target = out / (name + ".obj")
            opt, opts = "/O2", flags.copy()
            if name in ("hle_table", "kind_room", "game_funcs"):
                source, opt = out / source.name, "/O1"
            elif name == "cpu_check":
                opts = cc.CHECK_CFLAGS
            elif name == "tex_decode":
                source = root / "ssbu-recomp/runtime/tex_decode.c"
                opts += ["/I" + str(source.parent)]
            elif name == "tf_client_film_win":
                source = source.with_suffix(".cpp")
                opts += ["/MT", "/EHa"]
            if name in ("gpu_d3d11", "gpu_vk", "hle_movie_skip", "hle_tf_match_core"):
                opts += ["/DTF_WITH_GUARD", "/clang:-mprefer-vector-width=128",
                         "/clang:-fno-slp-vectorize"]
            print("Compiling", name, flush=True)
            subprocess.run(cc.compile_command(str(source), str(target), opt, opts), check=True)
        inputs.append(target)
    # The packaged codec archives use the baseline ISA in both variants.
    codec_libs.build(jobs=args.jobs, target="x86-64-v2")
    rsp = out / "engine.rsp"
    rsp.write_text("".join(f'"{p}"\n' for p in inputs), encoding="utf8")
    exe = out / "ssbu.exe"
    options = ["/HIGHENTROPYVA:NO", "/MANIFEST:NO", "/OPT:REF", "/OPT:NOICF",
               "/MAP:" + str(out / "engine.map")]
    libs = ["mfplat.lib", "mfuuid.lib", "mf.lib", *cc.SYSTEM_LIBS,
            "advapi32.lib", "shell32.lib", *cc.EXTRA_LIBS]
    subprocess.run([cc.CLANG, "/nologo", *cc.LINK_FLAGS, "@" + str(rsp), "/Fe" + str(exe),
                    "/link", *cc.LINK_OPTIONS, "/threads:1", *options,
                    "/NODEFAULTLIB:msvcrt.lib", *libs], check=True)
    print(hashlib.sha256(exe.read_bytes()).hexdigest(), exe)


if __name__ == "__main__":
    main()
