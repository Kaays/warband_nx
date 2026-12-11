/* wb_gl.c -- the runtime's hooks around eglSwapBuffers (gl_layer.h).
 *
 * The start-up CPU boost ends here: the first picture starts its count, and
 * each frame's dcr_boost_launch_tick ends it once the main menu is up or 90 s
 * have passed (RT_BOOST_LAUNCH_AFTER_PICTURE_MS, port_config.h). Without
 * these the boost -- and the GPU's 76.8 MHz minimum that comes with it --
 * stayed on for the whole session. MIT. */
#include <stdint.h>
#include <switch.h>

#include "dcr_boost.h"
#include "gl_layer.h"

#include "wb.h"

void port_gl_before_swap(void) { wb_gltrace_before_swap(); }

void port_gl_after_swap(uint32_t frame) {
  if (frame == 1)
    dcr_boost_first_picture();
  dcr_boost_launch_tick();
  wb_gltrace_after_swap(frame);
}
