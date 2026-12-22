/*************************************************/

#include <bread/wayland/wayland.h>

#if BREAD_WAYLAND

#include <errno.h>
#include <poll.h>
#include <string.h>

#include <htils/assert.h>
#include <htils/basictypes.h>
#include <htils/string.h>

#include <bread/event.h>
#include <bread/input.h>
#include <bread/log.h>
#include <bread/window.h>

#include <bread/wayland/wayland_clipboard.h>
#include <bread/wayland/wayland_input.h>

#include <wayland-client-protocol.h>
#include <wayland-client.h>

#include <wayland/text-input-unstable-v3-client-protocol.h>
#include <wayland/xdg-decoration-client-protocol.h>
#include <wayland/xdg-shell-client-protocol.h>

/*************************************************/

/**
 * @brief Ping the wm_base.
 *
 * @details Pings the wm_base, and responds with a pong.
 *
 * @param data The data pointer.
 * @param wm The wm_base.
 * @param serial The serial.
 *
 * @pre @c wm and @c serial must be valid.
 */
static void xdg_wm_base_ping(void *data, xdg_wm_base_t *wm, u32 serial) {
  bread_log_debug("Got wm_base ping");
  xdg_wm_base_pong(wm, serial);
}

//
//
//

/**
 * @brief The wm_base listener.
 *
 * @details Which is used to listen for pings.
 */
static const xdg_wm_base_listener_t xdg_wm_base_listener = {
    .ping = xdg_wm_base_ping,
};

//
//
//

/**
 * @brief Close the toplevel.
 *
 * @details Closes the toplevel, and sets the running flag to false.
 *
 * @param data The data pointer.
 * @param toplevel The toplevel.
 *
 * @pre @c data, and @c toplevel must be valid.
 */
static void xdg_toplevel_close(void *data, xdg_toplevel_t *toplevel) {
  bread_log_debug("Got toplevel close");
  wl_state_t *state = data;
  state->running = false;

  bread_event_t event = {.type = BREAD_EVENT_WINDOW_CLOSE};
  bread_fire_event(state->window, &event);
}

//
//
//

/**
 * @brief Configure the toplevel.
 *
 * @details Fires an event if the window size is changed.
 *
 * @param data The data pointer.
 * @param toplevel The toplevel.
 *
 * @pre @c data, and @c toplevel must be valid.
 */
static void xdg_toplevel_configure(void *data, xdg_toplevel_t *toplevel,
                                   i32 width, i32 height, wl_array_t *states) {
  bread_log_debug("Got toplevel configure");
  wl_state_t *state = data;
  if (width > 0 && height > 0) {
    bread_log_debug("Setting window size to %d x %d", width, height);
    state->width = (u16)(width > 65535 ? 65535 : width);
    state->height = (u16)(height > 65535 ? 65535 : height);
    state->window->width = state->width;
    state->window->height = state->height;

    if (state->viewport)
      wp_viewport_set_destination(state->viewport, state->width, state->height);

    bread_event_t event = {0};
    event.type = BREAD_EVENT_WINDOW_RESIZE;
    event.data.resize.width = state->width;
    event.data.resize.height = state->height;
    bread_fire_event(state->window, &event);
  }
}

//
//
//

/**
 * @brief The toplevel listener.
 *
 * @details Which is used to listen for toplevel events such as close and
 * configure.
 */
static const xdg_toplevel_listener_t xdg_toplevel_listener = {
    .close = xdg_toplevel_close,
    .configure = xdg_toplevel_configure,
};

//
//
//

/**
 * @brief Applies the compositor's preferred buffer scale.
 *
 * @details Stores the integer scale and sets it on the surface, then fires a
 * resize event at the unchanged logical size so the app re-renders at the new
 * physical resolution. Ignored while fractional scaling is active, which keeps
 * the buffer scale at 1 and maps the buffer through a viewport instead.
 *
 * @param data The @ref wl_state_t.
 * @param surface The surface whose buffer scale changed.
 * @param factor The preferred buffer scale (physical px per logical px).
 *
 * @pre @c data and @c surface must be valid.
 */
static void surface_preferred_buffer_scale(void *data, wl_surface_t *surface,
                                           i32 factor) {
  wl_state_t *state = data;
  if (factor < 1)
    factor = 1;

  if (state->fractional)
    return;

  if ((f32)factor == state->output_scale)
    return;

  state->output_scale = (f32)factor;
  wl_surface_set_buffer_scale(surface, factor);

  if (state->width == 0 || state->height == 0)
    return;

  bread_event_t event = {0};
  event.type = BREAD_EVENT_WINDOW_RESIZE;
  event.data.resize.width = state->width;
  event.data.resize.height = state->height;
  bread_fire_event(state->window, &event);
}

//
//
//

/**
 * @brief Applies the compositor's preferred fractional scale.
 *
 * @details Stores the scale and fires a resize event at the unchanged logical
 * size so the app re-renders its buffer at the new physical resolution. The
 * buffer scale stays 1; the surface's viewport maps the scaled buffer back to
 * the logical size.
 *
 * @param data The @ref wl_state_t.
 * @param fs The fractional scale object (unused).
 * @param scale The preferred scale numerator (denominator 120).
 *
 * @pre @c data must be valid.
 */
static void fractional_scale_preferred_scale(void *data,
                                             struct wp_fractional_scale_v1 *fs,
                                             u32 scale) {
  (void)fs;
  wl_state_t *state = data;
  f32 factor = scale > 0 ? (f32)scale / 120.0f : 1.0f;

  if (factor == state->output_scale)
    return;

  state->output_scale = factor;

  if (state->width == 0 || state->height == 0)
    return;

  bread_event_t event = {0};
  event.type = BREAD_EVENT_WINDOW_RESIZE;
  event.data.resize.width = state->width;
  event.data.resize.height = state->height;
  bread_fire_event(state->window, &event);
}

//
//
//

static const struct wp_fractional_scale_v1_listener fractional_scale_listener =
    {
        .preferred_scale = fractional_scale_preferred_scale,
};

//
//
//

/**
 * @brief Handles a surface entering an output.
 *
 * @details No-op: bread does not track which outputs a surface is on.
 *
 * @param data The @ref wl_state_t.
 * @param surface The surface that entered an output.
 * @param output The output entered.
 *
 * @pre @c data and @c surface must be valid.
 */
static void surface_enter(void *data, wl_surface_t *surface,
                          wl_output_t *output) {
  (void)data;
  (void)surface;
  (void)output;
}

//
//
//

/**
 * @brief Handles a surface leaving an output.
 *
 * @details No-op: bread does not track which outputs a surface is on.
 *
 * @param data The @ref wl_state_t.
 * @param surface The surface that left an output.
 * @param output The output left.
 *
 * @pre @c data and @c surface must be valid.
 */
static void surface_leave(void *data, wl_surface_t *surface,
                          wl_output_t *output) {
  (void)data;
  (void)surface;
  (void)output;
}

//
//
//

/**
 * @brief Handles the compositor's preferred buffer transform.
 *
 * @details No-op: the compositor applies the transform itself when the client
 * does not pre-rotate its buffer, so ignoring the preference is valid.
 *
 * @param data The @ref wl_state_t.
 * @param surface The surface whose preferred transform changed.
 * @param transform The preferred @c wl_output_transform value.
 *
 * @pre @c data and @c surface must be valid.
 */
static void surface_preferred_buffer_transform(void *data,
                                               wl_surface_t *surface,
                                               u32 transform) {
  (void)data;
  (void)surface;
  (void)transform;
}

//
//
//

static const wl_surface_listener_t wl_surface_listener = {
    .enter = surface_enter,
    .leave = surface_leave,
    .preferred_buffer_scale = surface_preferred_buffer_scale,
    .preferred_buffer_transform = surface_preferred_buffer_transform,
};

//
//
//

/**
 * @brief Configure the surface.
 *
 * @details Acks the configure. The pending size and viewport destination are
 * not applied from here: a commit issued in this callback carries no buffer, so
 * the compositor would scale the buffer already on screen into the new
 * geometry for one frame. Both ride the next buffer attach and commit, which
 * the renderer issues atomically.
 *
 * @param data The data pointer.
 * @param surface The surface.
 * @param serial The serial.
 *
 * @pre @c data, @c surface, and @c serial must be valid.
 */
static void xdg_surface_configure(void *data, xdg_surface_t *surface,
                                  u32 serial) {
  bread_log_debug("Got surface configure");
  wl_state_t *state = data;
  if (!state) {
    bread_log_fatal("No state, can't update surface");
    return;
  }

  xdg_surface_ack_configure(surface, serial);
}

//
//
//

/**
 * @brief The xdg surface listener.
 *
 * @details Which is used to listen for configure events.
 */
static const xdg_surface_listener_t xdg_surface_listener = {
    .configure = xdg_surface_configure,
};

//
//
//

/**
 * @brief Handes registry binds.
 *
 * @details Binds the compositor, shm, seat, and SSD manager. Binds and listens
 * the wm_base.
 *
 * @param data The data pointer.
 * @param registry The registry.
 * @param id The id.
 * @param interface The interface.
 * @param version The version.
 *
 * @pre @c data, @c registry, @c id, @c interface, and @c version must be valid.
 */
static void global_registry_handler(void *data, wl_registry_t *registry, u32 id,
                                    const cstr *interface, u32 version) {
  bread_log_debug("Handling registry event");
  wl_state_t *state = (wl_state_t *)data;

  if (strcmp(interface, wl_compositor_interface.name) == 0) {
    bread_log_debug("Binding compositor");
    u32 compos_version = (version < 6) ? version : 6;
    state->compositor = wl_registry_bind(registry, id, &wl_compositor_interface,
                                         compos_version);
  }

  else if (strcmp(interface, wl_shm_interface.name) == 0) {
    bread_log_debug("Binding shm");
    u32 shm_version = (version < 1) ? version : 1;
    state->shm = wl_registry_bind(registry, id, &wl_shm_interface, shm_version);
  }

  else if (strcmp(interface, wl_seat_interface.name) == 0) {
    bread_log_debug("Binding seat");
    bread_wayland_seat_bind(state, registry, id, version);
  }

  else if (strcmp(interface, wp_fractional_scale_manager_v1_interface.name) ==
           0) {
    state->fractional_manager = wl_registry_bind(
        registry, id, &wp_fractional_scale_manager_v1_interface, 1);
  }

  else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
    state->viewporter =
        wl_registry_bind(registry, id, &wp_viewporter_interface, 1);
  }

  else if (strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0) {
    state->text_input_manager =
        wl_registry_bind(registry, id, &zwp_text_input_manager_v3_interface, 1);
  }

  else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
    bread_log_debug("Binding SSD manager");
    u32 decoration_version = (version < 1) ? version : 1;
    state->decoration_manager =
        wl_registry_bind(registry, id, &zxdg_decoration_manager_v1_interface,
                         decoration_version);
  }

  else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
    bread_log_debug("Binding wm_base");
    u32 wm_version = (version < 1) ? version : 1;
    state->xdg_wm_base =
        wl_registry_bind(registry, id, &xdg_wm_base_interface, wm_version);
    xdg_wm_base_add_listener(state->xdg_wm_base, &xdg_wm_base_listener, state);
  }

  else if (strcmp(interface, wl_data_device_manager_interface.name) == 0) {
    bread_log_debug("Binding data_device_manager");
    u32 v = (version < 3) ? version : 3;
    state->data_device_manager =
        wl_registry_bind(registry, id, &wl_data_device_manager_interface, v);
  }
}

//
//
//

/**
 * @brief Removes the registry.
 * @details Noop because the registry is cleaned up in @ref wl_state_cleanup().
 *
 * @see @ref wl_state_cleanup().
 */
static void global_registry_remover(void *data, wl_registry_t *registry,
                                    u32 id) {}

//
//
//

/**
 * @brief Cleans up the wayland state.
 *
 * @details Cleans up the seat, decoration, decoration manager, xdg_toplevel,
 * xdg_surface, wl_surface, wm_base, shm, compositor, registry, and display if
 * they exist.
 *
 * @param state The wayland state.
 *
 * @pre @c state must be valid.
 */
static void wl_state_cleanup(wl_state_t *state) {
  bread_wayland_clipboard_cleanup(state);

  if (state->seat) {
    bread_log_debug("Cleaning up seat");
    bread_wayland_seat_cleanup(state);
    state->seat = null;
  }

  if (state->viewport) {
    wp_viewport_destroy(state->viewport);
    state->viewport = null;
  }

  if (state->fractional) {
    wp_fractional_scale_v1_destroy(state->fractional);
    state->fractional = null;
  }

  if (state->viewporter) {
    wp_viewporter_destroy(state->viewporter);
    state->viewporter = null;
  }

  if (state->fractional_manager) {
    wp_fractional_scale_manager_v1_destroy(state->fractional_manager);
    state->fractional_manager = null;
  }

  if (state->text_input_manager) {
    zwp_text_input_manager_v3_destroy(state->text_input_manager);
    state->text_input_manager = null;
  }

  if (state->decoration) {
    bread_log_debug("Destroying decoration");
    zxdg_toplevel_decoration_v1_destroy(state->decoration);
    state->decoration = null;
  }

  if (state->decoration_manager) {
    bread_log_debug("Destroying decoration manager");
    zxdg_decoration_manager_v1_destroy(state->decoration_manager);
    state->decoration_manager = null;
  }

  if (state->data_device) {
    bread_log_debug("Destroying data device");
    wl_data_device_destroy(state->data_device);
  }

  if (state->data_device_manager) {
    bread_log_debug("Destroying data device manager");
    wl_data_device_manager_destroy(state->data_device_manager);
  }

  if (state->xdg_toplevel) {
    bread_log_debug("Destroying toplevel");
    xdg_toplevel_destroy(state->xdg_toplevel);
    state->xdg_toplevel = null;
  }

  if (state->xdg_surface) {
    bread_log_debug("Destroying surface");
    xdg_surface_destroy(state->xdg_surface);
    state->xdg_surface = null;
  }

  if (state->wl_surface) {
    bread_log_debug("Destroying surface");
    wl_surface_destroy(state->wl_surface);
    state->wl_surface = null;
  }

  if (state->xdg_wm_base) {
    bread_log_debug("Destroying wm_base");
    xdg_wm_base_destroy(state->xdg_wm_base);
    state->xdg_wm_base = null;
  }

  if (state->shm) {
    bread_log_debug("Destroying shm");
    wl_shm_destroy(state->shm);
    state->shm = null;
  }

  if (state->compositor) {
    bread_log_debug("Destroying compositor");
    wl_compositor_destroy(state->compositor);
    state->compositor = null;
  }

  if (state->registry) {
    bread_log_debug("Destroying registry");
    wl_registry_destroy(state->registry);
    state->registry = null;
  }

  if (state->display) {
    bread_log_debug("Disconnecting from display");
    wl_display_disconnect(state->display);
    state->display = null;
  }
}

//
//
//

/**
 * @brief The registry listener.
 *
 * @details Which is used to listen for global resitry events.
 */
static const wl_registry_listener_t registry_listener = {
    .global = global_registry_handler,
    .global_remove = global_registry_remover,
};

//
//
//

/**
 * @brief Initializes the wayland window.
 *
 * @details Connects to the display socket, gets the screen, and creates the
 * window, sets the app-id, title and minimum size to what's specified if
 * they're defined in @c window.
 *
 * @param window The window to initialize.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_init(bread_window_t *window) {
  bread_log_debug("Initializing wayland window");

  arena_t *arena = window->arena;
  wl_state_t *state = arena_alloc(arena, wl_state_t, 1);
  state->repeat_key = BREAD_KEY_MAX;
  state->repeat_rate = 0;
  state->repeat_delay = 0;
  state->repeat_next = 0.0;
  state->repeat_raw_keycode = 0;
  state->window = window;
  state->output_scale = 1.0f;

  state->display = wl_display_connect(null);
  if (!state->display) {
    bread_log_fatal("Failed to connect to display socket");
    window->backend = null;
    return;
  }

  bread_log_debug("Setting window size to %d x %d", window->width,
                  window->height);
  state->width = window->width;
  state->height = window->height;

  bread_log_debug("Getting registry");
  state->registry = wl_display_get_registry(state->display);
  bread_log_debug("Adding registry listener");
  wl_registry_add_listener(state->registry, &registry_listener, state);

  bread_log_debug("Initializing seat");
  bread_wayland_seat_init(state);

  bread_log_debug("Flushing display");
  if (wl_display_roundtrip(state->display) == -1) {
    bread_log_fatal("Failed to roundtrip display");
    goto fail;
  }

  bread_wayland_clipboard_init(state);

  if (!state->compositor) {
    bread_log_fatal("No wl_compositor found");
    goto fail;
  }

  bread_log_debug("Creating surface");
  state->wl_surface = wl_compositor_create_surface(state->compositor);
  if (!state->wl_surface) {
    bread_log_fatal("Failed to create surface");
    goto fail;
  }

  wl_surface_add_listener(state->wl_surface, &wl_surface_listener, state);

  if (state->viewporter) {
    state->viewport =
        wp_viewporter_get_viewport(state->viewporter, state->wl_surface);
    if (state->width > 0 && state->height > 0)
      wp_viewport_set_destination(state->viewport, state->width, state->height);
  }

  if (state->fractional_manager && state->viewporter) {
    wl_surface_set_buffer_scale(state->wl_surface, 1);
    state->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(
        state->fractional_manager, state->wl_surface);
    wp_fractional_scale_v1_add_listener(state->fractional,
                                        &fractional_scale_listener, state);
  }

  if (!state->xdg_wm_base) {
    bread_log_fatal("xdg_wm_base is null");
    goto fail;
  }

  bread_log_debug("Getting xdg_surface");
  state->xdg_surface =
      xdg_wm_base_get_xdg_surface(state->xdg_wm_base, state->wl_surface);
  if (!state->xdg_surface) {
    bread_log_fatal("Failed to get xdg_surface");
    goto fail;
  }

  bread_log_debug("Adding xdg_surface listener");
  xdg_surface_add_listener(state->xdg_surface, &xdg_surface_listener, state);

  bread_log_debug("Getting toplevel");
  state->xdg_toplevel = xdg_surface_get_toplevel(state->xdg_surface);
  if (!state->xdg_toplevel) {
    bread_log_fatal("Failed to get toplevel");
    goto fail;
  }

  bread_log_debug("Adding toplevel listener");
  xdg_toplevel_add_listener(state->xdg_toplevel, &xdg_toplevel_listener, state);

  if (window->min_width > 0 && window->min_height > 0) {
    xdg_toplevel_set_min_size(state->xdg_toplevel, window->min_width,
                              window->min_height);
  }

  if (window->title) {
    bread_log_debug("Setting window title to %s",
                    string_to_cstr(window->title));
    xdg_toplevel_set_title(state->xdg_toplevel, string_to_cstr(window->title));
  }

  if (state->decoration_manager) {
    bread_log_debug("Getting decoration");
    state->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(
        state->decoration_manager, state->xdg_toplevel);
    zxdg_toplevel_decoration_v1_set_mode(
        state->decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  } else
    bread_log_debug("No decoration manager, disabling decoration");

  const cstr *app_id =
      window->class ? string_to_cstr(window->class) : htils_progname();
  bread_log_debug("Setting window app-id to %s", app_id);
  xdg_toplevel_set_app_id(state->xdg_toplevel, app_id);

  bread_log_debug("Committing surface");
  wl_surface_commit(state->wl_surface);
  bread_log_debug("Flushing display");

  if (wl_display_roundtrip(state->display) == -1) {
    bread_log_fatal("Failed to roundtrip display");
    goto fail;
  }

  bread_log_debug("Setting running to true");
  state->running = true;
  state->focused = true;
  bread_log_debug("Setting window backend");
  window->backend = state;
  return;

fail:
  wl_state_cleanup(state);
  window->backend = null;
}

//
//
//

static void wayland_repeat_tick(wl_state_t *state) {
  if (state->repeat_key >= BREAD_KEY_MAX || state->repeat_rate <= 0)
    return;

  f64 now = bread_wayland_now();
  if (now < state->repeat_next)
    return;

  state->repeat_next = now + 1.0 / (f64)state->repeat_rate;

  bread_event_t event = {0};
  event.type = BREAD_EVENT_KEY_PRESS;
  event.data.key.key = state->repeat_key;
  event.data.key.raw_keycode = state->repeat_raw_keycode;
  event.data.key.repeat = true;
  bread_fire_event(state->window, &event);
}

//
//
//

/**
 * @brief Polls or waits for events on the wayland window.
 *
 * @details Flushes the display, ticks keyboard repeat, then polls the display
 * file descriptor for up to @p timeout_ms. On events, reads and dispatches
 * them; on timeout (@c 0 returned), dispatches any pending events and flushes.
 *
 * @param window The window to poll for events.
 * @param timeout_ms The maximum time to block, in milliseconds; @c 0 polls
 * without blocking.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_poll_impl(bread_window_t *window, i32 timeout_ms) {
  wl_state_t *state = window->backend;
  if (!state) {
    bread_log_fatal("No state, can't poll events");
    return;
  }

  wl_display_flush(state->display);
  wayland_repeat_tick(state);

  struct pollfd fds = {
      .fd = wl_display_get_fd(state->display),
      .events = POLLIN,
  };

  int ret = poll(&fds, 1, timeout_ms);
  if (ret < 0) {
    bread_log_error("poll failed: %s", strerror(errno));
    return;
  }

  if (ret == 0) {
    wl_display_dispatch_pending(state->display);
    wl_display_flush(state->display);
    return;
  }

  if (fds.revents & (POLLERR | POLLHUP)) {
    bread_log_error("Wayland socket error, closing");
    state->running = false;
    return;
  }

  if (fds.revents & POLLIN) {
    bread_log_debug("Found event, processing");
    while (wl_display_prepare_read(state->display) != 0)
      wl_display_dispatch_pending(state->display);

    wl_display_flush(state->display);
    wl_display_read_events(state->display);
    wl_display_dispatch_pending(state->display);
  } else {
    bread_log_debug("No event, flushing");
    wl_display_dispatch_pending(state->display);
    wl_display_flush(state->display);
  }
}

//
//
//

/**
 * @brief Polls for events on the wayland window.
 *
 * @details Polls without blocking; equivalent to @ref wayland_poll_impl() with
 * a @p timeout_ms of @c 0.
 *
 * @param window The window to poll for events.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_poll_events(bread_window_t *window) {
  wayland_poll_impl(window, 0);
}

//
//
//

/**
 * @brief Waits for events on the wayland window.
 *
 * @details Blocks for up to @p timeout_ms, then reads and dispatches events;
 * equivalent to @ref wayland_poll_impl() with the given timeout.
 *
 * @param window The window to wait for events.
 * @param timeout_ms The maximum time to block, in milliseconds.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_wait_events(bread_window_t *window, i32 timeout_ms) {
  wayland_poll_impl(window, timeout_ms);
}

//
//
//

/**
 * @brief Checks if the wayland window should close.
 *
 * @details Useful for an application's event loop, and it's designed with
 * that in mind.
 *
 * @param window The window to check.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return true if the window should close, false if not.
 */
static b32 wayland_should_close(bread_window_t *window) {
  wl_state_t *state = window->backend;
  if (!state) {
    bread_log_fatal("Window already destroyed");
    return true;
  }
  return !state->running;
}

//
//
//

/**
 * @brief Destroys the wayland window.
 *
 * @details Cleans up the wayland state with @ref wl_state_cleanup(), and sets
 * the backend to null.
 *
 * @param window The window to destroy.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @see @ref bread_window_init(), @ref wl_state_cleanup().
 */
static void wayland_destroy(bread_window_t *window) {
  bread_log_debug("Destroying wayland window");
  wl_state_t *state = window->backend;
  if (!state) {
    bread_log_debug("Window already destroyed");
    return;
  }
  wl_state_cleanup(state);
  window->backend = null;
}

//
//
//

/**
 * @brief Gets the wayland surface.
 *
 * @details Which is the wl_surface, and the wl_display.
 *
 * @param window The window to get the surface from.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return The surface of the wayland window as a bread surface.
 */
static bread_surface_t wayland_get_surface(bread_window_t *window) {
  bread_log_debug("Getting wayland surface");
  wl_state_t *state = window->backend;
  if (!state)
    return (bread_surface_t){0};

  return (bread_surface_t){
      .handle = state->wl_surface,
      .display = state->display,
  };
}

//
//
//

/**
 * @brief Sets the title of the wayland window.
 *
 * @details Updates the internal title and sets the xdg_toplevel's title, then
 * commits the surface.
 *
 * @param window The window to set the title of.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_set_title(bread_window_t *window, const char *title) {
  if (!window || !window->backend || !title) {
    bread_log_error("Missing values, can't set title");
    return;
  }

  wl_state_t *state = window->backend;
  if (!state->xdg_toplevel) {
    bread_log_error("No xdg_toplevel, can't set title");
    return;
  }

  window->title = string_from_cstr(window->arena, title);
  if (!window->title || window->title->len == 0) {
    bread_log_error("Failed to set title, invalid title");
    return;
  }

  xdg_toplevel_set_title(state->xdg_toplevel, title);
  wl_surface_commit(state->wl_surface);
}

//
//
//

/**
 * @brief Sets the app-id of the wayland window.
 *
 * @details Sends the new app-id to the xdg_toplevel and commits the surface so
 * the compositor applies it.
 *
 * @param window The window to set the app-id of.
 * @param class_name The app-id to set.
 *
 * @pre
 * - @c window must be valid and created by @ref bread_window_init().
 * - @c class_name must be a valid null-terminated C-String.
 */
static void wayland_set_class(bread_window_t *window, const char *class_name) {
  if (!window || !window->backend || !class_name) {
    bread_log_error("Missing values, can't set class");
    return;
  }

  wl_state_t *state = window->backend;
  if (!state->xdg_toplevel) {
    bread_log_error("No xdg_toplevel, can't set class");
    return;
  }

  xdg_toplevel_set_app_id(state->xdg_toplevel, class_name);
  wl_surface_commit(state->wl_surface);
}

//
//
//

/**
 * @brief Sets the minimum size of the wayland window.
 *
 * @details Updates the internal minimum size and sets the xdg_toplevel's
 * minimum width, and height, then commits the surface. If width and height
 * passed are equal to the already set minimum size or 0 then this function
 * does nothing.
 *
 * @param window The window to set the minimum size of.
 * @param width The minimum width of the window.
 * @param height The minimum height of the window.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_set_min_size(bread_window_t *window, u16 width,
                                 u16 height) {
  wl_state_t *state = window->backend;
  if (!state || !state->xdg_toplevel)
    return;

  if ((width == window->min_width && height == window->min_height) ||
      (width == 0 && height == 0))
    return;

  window->min_width = width;
  window->min_height = height;

  xdg_toplevel_set_min_size(state->xdg_toplevel, width, height);
  wl_surface_commit(state->wl_surface);
}

//
//
//

/**
 * @brief Sets the wayland clipboard.
 *
 * @details Forwards to @ref bread_wayland_clipboard_set() when the window
 * has a backend.
 *
 * @param window The window to set the clipboard for.
 * @param text The text to copy, or null to clear.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void wayland_clipboard_set(bread_window_t *window, const cstr *text) {
  if (!window || !window->backend)
    return;
  bread_wayland_clipboard_set(window->backend, text);
}

//
//
//

/**
 * @brief Gets the wayland clipboard.
 *
 * @details Forwards to @ref bread_wayland_clipboard_get() when the window
 * has a backend.
 *
 * @param window The window to read the clipboard for.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return The clipboard text, or null when empty or unavailable.
 */
static const cstr *wayland_clipboard_get(bread_window_t *window) {
  if (!window || !window->backend)
    return null;
  return bread_wayland_clipboard_get(window->backend);
}

//
//
//

/**
 * @brief Get the wayland backend.
 *
 * @param init The init function.
 * @param poll_events The poll events function.
 * @param should_close The should close function.
 * @param destroy The destroy function.
 * @param get_surface The get surface function.
 * @param set_title The set title function.
 * @param set_class The set class function.
 * @param set_min_size The set min size function.
 * @param clipboard_set The clipboard set function.
 * @param clipboard_get The clipboard get function.
 * @param backend_type The backend type which is BREAD_BACKEND_WAYLAND.
 */
const bread_backend_vtable_t bread_wayland_backend = {
    .init = wayland_init,
    .poll_events = wayland_poll_events,
    .wait_events = wayland_wait_events,
    .should_close = wayland_should_close,
    .destroy = wayland_destroy,
    .get_surface = wayland_get_surface,
    .set_title = wayland_set_title,
    .set_class = wayland_set_class,
    .set_min_size = wayland_set_min_size,
    .clipboard_set = wayland_clipboard_set,
    .clipboard_get = wayland_clipboard_get,
    .backend_type = BREAD_BACKEND_WAYLAND,
};
#endif // BREAD_WAYLAND
