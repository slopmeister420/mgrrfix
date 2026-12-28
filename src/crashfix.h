#pragma once

// guards against game crashes, gameplay bug fixes
namespace crashfix {

// fixWigB: infinite wig b behaves as described (silentpatch's fix)
// retryRank: retrying after a death keeps s rank reachable, like a pause menu restart
// arWhileSprinting: ar mode is not switched off by sprinting
// barriersAtResults: the battle barriers drop when the result appears, not when it closes
void Init(bool fixWigB, bool retryRank, bool arWhileSprinting, bool barriersAtResults);

} // namespace crashfix
