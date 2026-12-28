"""Compile only the arm64 runtime objects, without launching or packaging a game."""
from pathlib import Path
import sys,subprocess
base=Path(__file__).resolve().parent
tree=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve()
rt=tree/'runtime'
sdk=subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()
opts=['-arch','arm64','-mmacosx-version-min=14.0','-isysroot',sdk,'-mcpu=apple-m1','-O2','-fno-strict-aliasing','-ffp-contract=off','-fno-stack-protector','-w','-DSSBU_HAVE_OPUS','-DSSBU_HAVE_VPX','-DSSBU_HAVE_SDL3','-I',rt/'macos/include','-I',rt/'linux/include','-I',rt,'-I',tree/'build-mac/gen','-F',tree/'deps/SDL3','-I',tree/'third_party/libvpx']
gen=tree/'build-mac/gen'
gen.mkdir(exist_ok=True,parents=True)
tool=gen/'make_overlay_font'
subprocess.run(['xcrun','clang',*opts[:5],'-O1','-fobjc-arc','-w',tree/'tools/mac/make_overlay_font.m','-o',tool,'-framework','CoreText','-framework','CoreGraphics','-framework','Foundation'],check=True)
subprocess.run([tool,gen/'overlay_font.h'],check=True)
for target in (base/'objects.txt').read_text().splitlines():
    obj=out/target
    obj.parent.mkdir(parents=True,exist_ok=True)
    src,=[(rt/target).with_suffix(ext) for ext in ('.c','.S','.m','.cpp','.mm') if (rt/target).with_suffix(ext).is_file()]
    cxx=src.suffix in ('.cpp','.mm')
    flags=[] if src.stem in ('tf_client_film_mac','gpu_metal','ipc_audio','hle_tf_guard','hle_tf_match_core') else ['-fvisibility=hidden']
    if cxx:flags+=['-std=c++17']
    if src.suffix in ('.m','.mm'):flags+=['-fobjc-arc']
    if src.stem=='hle_tf_bridge':flags+=['-DTF_WITH_GUARD']
    arguments=opts
    if src.stem in ('host','tf_player_ui','hle_tf_window','hle_tf_bridge','hle_fight_test','hle_hid','hle_pl','hle_rb_core','hle_rb_state','hle_tf_obs','memory') and target not in ('linux/memory.o',):
        arguments=[*opts[:5],'-O2','-w','-D_GNU_SOURCE','-DSSBU_MACOS',*opts[opts.index('-I'):]]
        flags=[f for f in flags if f!='-fvisibility=hidden']
    subprocess.run(['xcrun','clang++' if cxx else 'clang',*arguments,*flags,'-c',src,'-o',obj],check=True)
