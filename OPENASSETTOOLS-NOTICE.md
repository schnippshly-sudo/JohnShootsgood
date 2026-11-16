# OpenAssetTools integration notice

KisakCOD Multiplayer statically links OpenAssetTools' T4 zone-loading implementation from the separately maintained OpenAssetTools project:

- Project: https://github.com/Laupetin/OpenAssetTools
- Version used: `v0.34.0-25-g2826174`
- Commit: `2826174cf74dd6a94bcc0a1b96c1967aa3d8d760`
- License: GNU General Public License, version 3 (GPL-3.0)
- Linked components include `ZoneLoading`, `ZoneCommon`, `ObjCommon`, `Parser`, `Common`, `Cryptography`, `Utils`, `XMemCompress`, and their compression/crypto dependencies.

The KisakCOD adapter is in `src/database/db_t4_oat_adapter.cpp` and `.h`. OpenAssetTools' source and its license remain in the OpenAssetTools tree; this file records the linked component provenance and license for the combined build. KisakCOD is also distributed under GPLv3.
