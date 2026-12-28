# Build verification

The hashes in the README identify the files distributed with the app. We compared the runtime archives inside the release packages, including both Windows instruction sets. These checks cover engine builds only. We did not run the game.

## Mac 0.2.22

A clean build from the Mac patch produced all 125 runtime objects byte for byte. The standalone native bridge had the same Mach-O UUID and the same bytes in all 10 file-backed sections as the distributed library. The distributed library carries the app’s signing information.

## Windows 0.2.22

For each CPU variant the original link used 122 compiled runtime objects, one icon and manifest resource, and libraries. We rebuilt the objects from source with clang-cl 23.1.3. In a comparison using the original include order, 120 objects differed only in the COFF timestamp. The film encoder had different internal C++ symbol names. The H.264 decoder had four extra Windows SDK constants. All 122 objects had matching executable sections. The resource matched exactly.

The linked executables differed beyond the timestamp, including in machine code and data. The results above describe the runtime objects before the final link. We have not established a byte-identical Windows build.

### Historical overlay difference

The original Windows 0.2.22 Vulkan translation unit used the unmodified v0.6.3 `runtime/gpu_overlay.h` with capacity for 24 image parts. The overlay producer used the updated header with capacity for 512. Our comparison of the original Vulkan object confirmed this difference. We do not recommend running the mismatched build.

The platform patch contains the updated header. The normal build uses it consistently and the preparation script adds compile-time checks to both files. This intentionally changes the 0.2.22 Vulkan object. The original header remains available in the pinned upstream commit for source comparison.

## Windows 0.2.23

The release changed four of the 123 ordered link inputs per CPU variant. We rebuilt the Direct3D 11, Vulkan, movie and match units from the 0.2.23 patch. All four matched their release objects apart from the COFF timestamp on both variants. We also rebuilt the overlay producer and confirmed it matched apart from the timestamp. Both Windows builds now use the same overlay capacity.

For this check we linked those objects with the unchanged objects and codecs from the clean 0.2.22 rebuild. The executable sections of all 122 runtime objects matched those of the release inputs. The two final executables still differed in code, data and relocations. Both link maps contained the bridge, guard, fight observer and video capture symbols.
