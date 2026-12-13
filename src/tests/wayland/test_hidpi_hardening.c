/* Comprehensive Wayland HiDPI hardening test:
 *  - zxdg_output_v1 logical size stays consistent with wl_output.scale (1 -> 2 -> 3)
 *  - 1x1 buffer with buffer_scale=2 clamps to non-zero surface size
 *  - off-edge popup with RESIZE_X|RESIZE_Y at scale 2 gets positive dimensions
 *  - huge positioner offsets/sizes at scale 2 do not overflow or crash
 *  - wp_viewport.set_source fixed-point overflow is caught as OUT_OF_BUFFER
 */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#include "e_wl_testkit.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

#define PROG "test-hidpi-hardening"
#define APP_ID "e.test.hidpi-hardening"

typedef struct
{
   Tk *tk;
   struct wl_shm *shm;
   int configured;
   int popup_w, popup_h;
   int logical_w, logical_h;
} Ctx;

static void
_configure(void *data, struct xdg_surface *xdg_surface, uint32_t serial)
{
   Ctx *ctx = data;

   xdg_surface_ack_configure(xdg_surface, serial);
   ctx->configured++;
}

static const struct xdg_surface_listener _xdg_surface_listener =
{
   _configure
};

static void
_popup_configure(void *data, struct xdg_popup *popup __attribute__((unused)),
                 int32_t x __attribute__((unused)),
                 int32_t y __attribute__((unused)),
                 int32_t w, int32_t h)
{
   Ctx *ctx = data;

   ctx->popup_w = w;
   ctx->popup_h = h;
}

static void
_popup_done(void *data __attribute__((unused)),
            struct xdg_popup *popup __attribute__((unused)))
{
}

static const struct xdg_popup_listener _popup_listener =
{
   .configure = _popup_configure,
   .popup_done = _popup_done,
};

static void
_xdg_output_logical_position(void *data __attribute__((unused)),
                             struct zxdg_output_v1 *o __attribute__((unused)),
                             int32_t x __attribute__((unused)),
                             int32_t y __attribute__((unused)))
{
}

static void
_xdg_output_logical_size(void *data,
                         struct zxdg_output_v1 *o __attribute__((unused)),
                         int32_t w, int32_t h)
{
   Ctx *ctx = data;

   ctx->logical_w = w;
   ctx->logical_h = h;
}

static void
_xdg_output_done(void *data __attribute__((unused)),
                 struct zxdg_output_v1 *o __attribute__((unused)))
{
}

static void
_xdg_output_name(void *data __attribute__((unused)),
                 struct zxdg_output_v1 *o __attribute__((unused)),
                 const char *name __attribute__((unused)))
{
}

static void
_xdg_output_description(void *data __attribute__((unused)),
                        struct zxdg_output_v1 *o __attribute__((unused)),
                        const char *desc __attribute__((unused)))
{
}

static const struct zxdg_output_v1_listener _xdg_output_listener =
{
   _xdg_output_logical_position,
   _xdg_output_logical_size,
   _xdg_output_done,
   _xdg_output_name,
   _xdg_output_description,
};

static struct wl_buffer *
_buffer(Ctx *ctx, int w, int h)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   int fd;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, w * h * 4) < 0))
     tk_fail(ctx->tk, "cannot make a %dx%d buffer", w, h);
   pool = wl_shm_create_pool(ctx->shm, fd, w * h * 4);
   buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                      WL_SHM_FORMAT_XRGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   return buffer;
}

int
main(void)
{
   struct zxdg_output_manager_v1 *xdg_out_mgr;
   struct zxdg_output_v1 *xdg_out;
   struct wl_output *output;
   struct wp_viewporter *viewporter;
   struct wp_viewport *viewport;
   struct xdg_surface *xdg_surface, *popup_xdg;
   struct xdg_toplevel *toplevel;
   struct xdg_positioner *pos;
   struct xdg_popup *popup;
   struct wl_surface *surface, *popup_surface;
   struct wl_test *tester;
   Ctx ctx = { 0 };
   int w, h, configured;

   ctx.tk = tk_connect(PROG);
   tester = tk_bind(ctx.tk, &wl_test_interface, 10);
   ctx.shm = tk_bind(ctx.tk, &wl_shm_interface, 1);
   output = tk_bind(ctx.tk, &wl_output_interface, 3);
   xdg_out_mgr = tk_bind(ctx.tk, &zxdg_output_manager_v1_interface, 3);
   viewporter = tk_bind(ctx.tk, &wp_viewporter_interface, 1);
   if (!tester || !output || !xdg_out_mgr || !viewporter)
     tk_fail(ctx.tk, "missing required Wayland globals");

   /* 1. zxdg_output_v1 logical size tracks wl_output scale 1 -> 2 -> 3. */
   xdg_out = zxdg_output_manager_v1_get_xdg_output(xdg_out_mgr, output);
   zxdg_output_v1_add_listener(xdg_out, &_xdg_output_listener, &ctx);
   tk_sync(ctx.tk);
   if ((ctx.logical_w != 1024) || (ctx.logical_h != 768))
     tk_fail(ctx.tk, "scale 1 logical size is %dx%d, expected 1024x768",
             ctx.logical_w, ctx.logical_h);

   wl_test_output_scale_set(tester, 0, 2);
   tk_sync(ctx.tk);
   if ((ctx.logical_w != 512) || (ctx.logical_h != 384))
     tk_fail(ctx.tk, "scale 2 logical size is %dx%d, expected 512x384",
             ctx.logical_w, ctx.logical_h);

   wl_test_output_scale_set(tester, 0, 3);
   tk_sync(ctx.tk);
   if ((ctx.logical_w != 341) || (ctx.logical_h != 256))
     tk_fail(ctx.tk, "scale 3 logical size is %dx%d, expected 341x256",
             ctx.logical_w, ctx.logical_h);

   wl_test_output_scale_set(tester, 0, 2);
   tk_sync(ctx.tk);

   /* 2. 1x1 buffer at buffer_scale=2 must clamp to >= 1 surface unit (2x2 canvas px). */
   surface = tk_surface_new(ctx.tk);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), surface);
   xdg_surface_add_listener(xdg_surface, &_xdg_surface_listener, &ctx);
   toplevel = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_set_app_id(toplevel, APP_ID);
   wl_surface_commit(surface);
   while (!ctx.configured)
     wl_display_dispatch(tk_display(ctx.tk));

   wl_surface_set_buffer_scale(surface, 2);
   wl_surface_attach(surface, _buffer(&ctx, 1, 1), 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, 1, 1);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);
   tk_expect(ctx.tk, APP_ID);
   tk_surface_geometry(ctx.tk, surface, NULL, NULL, &w, &h);
   if ((w < 1) || (h < 1))
     tk_fail(ctx.tk, "1x1 buffer at buffer_scale=2 produced %dx%d window", w, h);

   /* Resize parent to normal 200x100 surface at scale 2 (400x200 canvas). */
   wl_surface_set_buffer_scale(surface, 2);
   wl_surface_attach(surface, _buffer(&ctx, 400, 200), 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, 400, 200);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);

   /* 3. Off-edge popup with RESIZE_X|RESIZE_Y at scale 2 must stay positive. */
   pos = xdg_wm_base_create_positioner(tk_wm_base(ctx.tk));
   xdg_positioner_set_size(pos, 100, 100);
   xdg_positioner_set_anchor_rect(pos, -5000, -5000, 10, 10);
   xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
   xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_TOP_LEFT);
   xdg_positioner_set_constraint_adjustment(
     pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_X |
          XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);
   popup_surface = tk_surface_new(ctx.tk);
   popup_xdg = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), popup_surface);
   xdg_surface_add_listener(popup_xdg, &_xdg_surface_listener, &ctx);
   popup = xdg_surface_get_popup(popup_xdg, xdg_surface, pos);
   xdg_popup_add_listener(popup, &_popup_listener, &ctx);
   xdg_positioner_destroy(pos);
   configured = ctx.configured;
   wl_surface_commit(popup_surface);
   while (ctx.configured == configured)
     wl_display_dispatch(tk_display(ctx.tk));
   if ((ctx.popup_w < 1) || (ctx.popup_h < 1))
     tk_fail(ctx.tk, "off-edge popup configured with non-positive %dx%d",
             ctx.popup_w, ctx.popup_h);
   xdg_popup_destroy(popup);
   xdg_surface_destroy(popup_xdg);
   wl_surface_destroy(popup_surface);
   tk_settle(ctx.tk);

   /* 4. Huge positioner offset/size at scale 2 must not overflow or crash. */
   pos = xdg_wm_base_create_positioner(tk_wm_base(ctx.tk));
   xdg_positioner_set_size(pos, 0x3fffffff, 0x3fffffff);
   xdg_positioner_set_anchor_rect(pos, 0x3fffffff, 0x3fffffff, 10, 10);
   xdg_positioner_set_offset(pos, 0x3fffffff, 0x3fffffff);
   xdg_positioner_set_constraint_adjustment(
     pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_X |
          XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);
   popup_surface = tk_surface_new(ctx.tk);
   popup_xdg = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), popup_surface);
   xdg_surface_add_listener(popup_xdg, &_xdg_surface_listener, &ctx);
   popup = xdg_surface_get_popup(popup_xdg, xdg_surface, pos);
   xdg_popup_add_listener(popup, &_popup_listener, &ctx);
   xdg_positioner_destroy(pos);
   configured = ctx.configured;
   wl_surface_commit(popup_surface);
   while (ctx.configured == configured)
     wl_display_dispatch(tk_display(ctx.tk));
   if ((ctx.popup_w < 1) || (ctx.popup_h < 1))
     tk_fail(ctx.tk, "huge popup configured with non-positive %dx%d",
             ctx.popup_w, ctx.popup_h);
   xdg_popup_destroy(popup);
   xdg_surface_destroy(popup_xdg);
   wl_surface_destroy(popup_surface);
   tk_settle(ctx.tk);

   /* 5. wp_viewport fixed-point src_x + src_w signed overflow must be rejected
    * as WP_VIEWPORT_ERROR_OUT_OF_BUFFER (never wrap negative and pass). */
   viewport = wp_viewporter_get_viewport(viewporter, surface);
   wp_viewport_set_source(viewport, 0x60000000, 0, 0x30000000, wl_fixed_from_int(10));
   wp_viewport_set_destination(viewport, 100, 50);
   wl_surface_commit(surface);
   if (tk_protocol_error(ctx.tk, NULL) != WP_VIEWPORT_ERROR_OUT_OF_BUFFER)
     {
        fprintf(stderr, PROG ": fixed-point viewport source overflow was accepted\n");
        return 1;
     }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
