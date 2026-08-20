#pragma once

// SOH [FrameTrace] Per-frame CSV trace of the input -> player pipeline.
//
// Built to settle "this frame-perfect setup needs its input one frame later than on a reference platform"
// questions with data instead of reasoning. Writes one row per HOST frame (not per game frame), with a
// `ticked` column marking the frames where game logic actually ran -- so the frozen frames of a pause /
// frame-advance cycle are visible too, which is exactly where inputs get consumed without the player seeing
// them.
//
// Output: frame_trace.csv next to the app directory. Enabling starts a fresh file; disabling closes it.
//
// C hook (declared extern at its call site, following the ClipLab / SaveAnywhereMacro precedent):
//  - FrameTrace_PostFrame(void): graph.c end-of-frame safe point, after Graph_Update, so positions and
//    velocities are the post-movement values for that frame.

#ifdef __cplusplus
extern "C" {
#endif

void FrameTrace_PostFrame(void);

#ifdef __cplusplus
}
#endif
