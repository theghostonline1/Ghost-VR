/* The original PS VR's lens view, from its own distortion pass (libSceHmd's
 * sceHmdDistortionPsShader, disassembled 10-31 with tools/gcn7_dis.py; research/03 section 1).
 *
 * Per eye the pass maps a panel pixel to lens units (1 unit = 33.15 mm): x = u * 1.88973 - 0.944867
 * + cx, y = v * 2.12594 - 1.06297 + cy, draws black outside r = 1, and samples the game's eye
 * picture at the view tangent t = p * (k0 + k1 r^2 + k2 r^4 + k3 r^6 + k4 r^8), one polynomial per
 * colour. Sony's reported field of view (1.20743 out, 1.181346 in, 1.262872 up and down) is the
 * bounding box of the blue channel's visible region; the picture's corners and the sides near
 * its middle row were never on a PS VR screen. Tangents: x right, y down. */
#ifndef PSVR1_OPTICS_H
#define PSVR1_OPTICS_H

enum { PSVR1_RED, PSVR1_GREEN, PSVR1_BLUE };

/* 1 if PS VR showed view tangent (tx, ty) of eye 0 (left) / 1 (right) in channel ch. */
int psvr1_visible(int eye, int ch, float tx, float ty);

/* How much of view tangent (tx, ty) of eye 0 / 1 a soft edge hides, 0 (shown) to 1 (hidden): an
 * ellipse through PS VR's visible extents along the middle row and column (red channel), clear
 * inside 88% of it and fading to black just past it. The hard lens outline drew a black rim and two
 * semicircles at the far sides inside PS VR2's wider view (user 11-07); this keeps the periphery PS
 * VR games never drew dark without either. */
float psvr1_soft_edge(int eye, float tx, float ty);

#endif
