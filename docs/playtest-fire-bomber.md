# Fire and Bomber playtest checks

## Fire (#345)

The original source helmet narrowly cleared the shell. Triangle reduction bridged the inner band and produced intersections in both packed LODs. Keep the fitted helmet out of reduction. The updated masters use uniform 1.075 scaling about the cranial pivot. The shell and helmet are rigid siblings with no independent animation channels. Minimum triangle distances measured in their shared space were 0.013611 and 0.015669 for the masters, and 0.014042 and 0.015825 for the rebuilt pack. All nine flame, roll and ember groups use 1.25 scaling around their individual bottom planes.

The 39-material Fire model uses solar slots 36 and 37. The previous 32-slot loader fell back to slot zero. CPU and shader tables now have 64 slots. The shader retains vertex alpha for painted light volumes and ignores reflective opacity and lighting on those surfaces. The blend pass already uses straight alpha and disables depth writes.

Inspect the helmet in Idle, Walk and Attack. Use StartFire for the lens and Death4 for the full flames. Cycles previews show asset changes only. Both shader variants linked under GLSL 330, the macOS define and GLSL ES 300. Desktop Release and WebAssembly built. The desktop gameplay smoke test does not isolate the lens.

## Bomber (#346)

The studio gait and motion bakers produced two strides per phase. The corrected assets use one 145-key stride in 0.600 s. At normal scale the local stance slope is 0.798 / (1.40 * 0.985). A recovery margin keeps toe-off and landing near the stance velocity during 30 Hz pose interpolation. Both clips have zero endpoint error. Maximum planted-pad drift was 1.16e-7 tiles at source keys and 6.51e-5 tiles in a sampled 18/19-interval interpolation check. Reject double-cycle masters at pack time.

Rebuild from corrected masters. Preserve marked rigs through the mobile texture pass. All 14 checked source and packed GLBs validated without errors or warnings. Generated packs, studio sources and proofs are separate from this renderer change.
