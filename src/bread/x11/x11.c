/*************************************************/

#include <bread/x11/x11.h>

#if BREAD_X11

#include <poll.h>
#include <stdlib.h>
#include <string.h>

#include <htils/arena.h>
#include <htils/assert.h>
#include <htils/string.h>

#include <bread/log.h>
#include <bread/types.h>
#include <bread/window.h>
#include <bread/x11/x11_clipboard.h>
#include <bread/x11/x11_input.h>

#include <xcb/xcb.h>
#include <xcb/xcb_icccm.h>

/*************************************************/

/**
 * @brief Interns an atom.
 *
 * @details Takes the name, interns it into an atom, then returns the atom.
 *
 * @param conn The xcb connection.
 * @param name The name of the atom.
 *
 * @pre
 * - @c conn must be a valid xcb connection.
 * - @c name must be a valid null-terminated C-String.
 */
static xcb_atom_t intern_atom(xcb_connection_t *conn, const cstr *name) {
  bread_log_debug("Interning atom");

  xcb_intern_atom_cookie_t cookie =
      xcb_intern_atom(conn, 0, strlen(name), name);
  xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(conn, cookie, null);

  xcb_atom_t atom = XCB_ATOM_NONE;
  if (reply) {
    bread_log_debug("Got atom");
    atom = reply->atom;
    free(reply);
  }

  return atom;
}

//
//
//

/**
 * @brief Reads the Xft.dpi scale from the root resource manager.
 *
 * @details Parses @c Xft.dpi out of the root window's @c RESOURCE_MANAGER
 * property. A missing or malformed value yields 1.0.
 *
 * @param state The X11 state, connected and with a screen.
 *
 * @return The scale in drawable pixels per logical pixel (1.0 when unset).
 *
 * @pre @c state must be connected and have a screen.
 */
static f32 x11_read_scale(x11_state_t *state) {
  f32 scale = 1.0f;
  xcb_get_property_cookie_t cookie = xcb_get_property(
      state->connection, 0, state->screen->root, XCB_ATOM_RESOURCE_MANAGER,
      XCB_ATOM_STRING, 0, 0xFFFFFFFFu);
  xcb_get_property_reply_t *reply =
      xcb_get_property_reply(state->connection, cookie, null);
  if (!reply)
    return scale;

  int len = xcb_get_property_value_length(reply);
  if (len > 0) {
    char *rm = malloc((size_t)len + 1);
    if (rm) {
      memcpy(rm, xcb_get_property_value(reply), (size_t)len);
      rm[len] = '\0';
      char *dpi_str = strstr(rm, "Xft.dpi:");
      if (dpi_str) {
        int dpi = (int)strtol(dpi_str + 8, null, 10);
        if (dpi > 0)
          scale = (f32)dpi / 96.0f;
      }
      free(rm);
    }
  }
  free(reply);
  return scale;
}

//
//
//

/**
 * @brief Cleans up the X11 state.
 *
 * @details Destroys the window if it exists, and disconnects the xcb connection
 * if it exists.
 *
 * @param state The X11 state.
 *
 * @pre @c state must be valid and created by @ref x11_init().
 *
 * @see @ref x11_init().
 */
static void x11_state_cleanup(x11_state_t *state) {
  bread_log_debug("Cleaning up x11 state");

  bread_x11_clipboard_cleanup(state);
  bread_x11_ime_cleanup(state);

  if (state->xcb_window) {
    bread_log_debug("Destroying window");
    xcb_destroy_window(state->connection, state->xcb_window);
    state->xcb_window = XCB_NONE;
  }

  if (state->connection) {
    bread_log_debug("Disconnecting from X server");
    xcb_disconnect(state->connection);
    state->connection = null;
  }

  if (state->xkb_context) {
    bread_log_debug("Unrefing xkb context");
    xkb_context_unref(state->xkb_context);
    state->xkb_context = null;
  }

  if (state->xkb_keymap) {
    bread_log_debug("Unrefing xkb keymap");
    xkb_keymap_unref(state->xkb_keymap);
    state->xkb_keymap = null;
  }

  if (state->xkb_state) {
    bread_log_debug("Unrefing xkb state");
    xkb_state_unref(state->xkb_state);
    state->xkb_state = null;
  }
}

//
//
//

/**
 * @brief Builds the X11 WM_CLASS property value from a class name.
 *
 * @details WM_CLASS carries the instance name and class name as two
 * consecutive NUL-terminated strings; bread uses the same name for both.
 *
 * @param arena The arena to allocate from.
 * @param name The class name to encode.
 *
 * @return The encoded WM_CLASS value.
 *
 * @pre
 * - @c arena must be valid and cannot be null.
 * - @c name must be valid and cannot be null.
 */
static string *x11_wm_class(arena_t *arena, const cstr *name) {
  u64 len = strlen(name);
  string *wm_class = string_new(arena, len * 2 + 2);
  memcpy(wm_class->base, name, len);
  memset(wm_class->base + len, 0, 1);
  memcpy(wm_class->base + len + 1, name, len);
  memset(wm_class->base + len * 2 + 1, 0, 1);
  return wm_class;
}

//
//
//

/**
 * @brief Initializes the X11 window.
 *
 * @details Creates the X11 state, sets the window backend, initializes the xcb
 * connection, screens, and window, and sets the running flag to true.
 *
 * @param window The window to initialize.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @see @ref bread_window_init()().
 */
static void x11_init(bread_window_t *window) {
  bread_log_debug("Initializing x11 window");
  arena_t *arena = window->arena;
  x11_state_t *state = arena_alloc(arena, x11_state_t, 1);
  window->backend = state;
  state->window = window;
  const cstr *class_name =
      window->class ? string_to_cstr(window->class) : htils_progname();
  string *wm_class = x11_wm_class(arena, class_name);

  int screen_num = 0;
  bread_log_debug("Connecting to X server");
  state->connection = xcb_connect(null, &screen_num);
  state->screen_number = screen_num;
  state->xim = null;
  state->xim_ic = 0;

  int has_error = xcb_connection_has_error(state->connection);
  if (has_error) {
    bread_log_error("Failed to connect to X server: %d", has_error);
    xcb_disconnect(state->connection);
    window->backend = null;
    return;
  }

  bread_log_debug("Getting screen info");
  const xcb_setup_t *setup = xcb_get_setup(state->connection);
  xcb_screen_iterator_t iter = xcb_setup_roots_iterator(setup);
  for (int i = 0; i < screen_num; i++) {
    xcb_screen_next(&iter);
  }

  bread_log_debug("Setting up window");
  state->screen = iter.data;
  if (!state->screen) {
    bread_log_fatal("Failed to get screen");
    x11_state_cleanup(state);
    window->backend = null;
    return;
  }

  state->scale = x11_read_scale(state);

  u32 root_mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
  xcb_change_window_attributes(state->connection, state->screen->root,
                               XCB_CW_EVENT_MASK, &root_mask);

  state->width = window->width;
  state->height = window->height;

  u16 device_width = (u16)((f32)window->width * state->scale + 0.5f);
  u16 device_height = (u16)((f32)window->height * state->scale + 0.5f);

  state->xcb_window = xcb_generate_id(state->connection);
  if (state->xcb_window == XCB_NONE) {
    bread_log_fatal("Failed to generate window id");
    x11_state_cleanup(state);
    window->backend = null;
    return;
  }

  bread_log_debug("Creating window with mask");
  u32 value_mask = XCB_CW_BIT_GRAVITY | XCB_CW_EVENT_MASK;
  u32 value_list[] = {
      XCB_GRAVITY_NORTH_WEST,
      XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY |
          XCB_EVENT_MASK_ENTER_WINDOW | XCB_EVENT_MASK_KEY_PRESS |
          XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_BUTTON_PRESS |
          XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION |
          XCB_EVENT_MASK_FOCUS_CHANGE};

  xcb_create_window(state->connection, XCB_COPY_FROM_PARENT, state->xcb_window,
                    state->screen->root, 0, 0, device_width, device_height, 0,
                    XCB_WINDOW_CLASS_INPUT_OUTPUT, state->screen->root_visual,
                    value_mask, value_list);

  if (window->title) {
    bread_log_debug("Setting window title to %s",
                    string_to_cstr(window->title));
    xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                        state->xcb_window, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8,
                        window->title->len, window->title->base);
  }

  xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                      state->xcb_window, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8,
                      wm_class->len, wm_class->base);

  bread_log_debug("Setting intern WM_PROTOCOLS");
  state->wm_protocols = intern_atom(state->connection, "WM_PROTOCOLS");
  bread_log_debug("Setting intern WM_DELETE_WINDOW");
  state->wm_delete_window = intern_atom(state->connection, "WM_DELETE_WINDOW");
  bread_log_debug("Setting intern _NET_WM_NAME");
  state->net_wm_name = intern_atom(state->connection, "_NET_WM_NAME");
  bread_log_debug("Setting intern CLIPBOARD");
  state->clipboard_atom = intern_atom(state->connection, "CLIPBOARD");
  bread_log_debug("Setting intern UTF8_STRING");
  state->utf8_atom = intern_atom(state->connection, "UTF8_STRING");
  bread_log_debug("Setting intern TARGETS");
  state->targets_atom = intern_atom(state->connection, "TARGETS");
  bread_log_debug("Setting intern BREAD_CLIPBOARD");
  state->prop_atom = intern_atom(state->connection, "BREAD_CLIPBOARD");

  bread_log_debug("Setting WM_PROTOCOLS");
  xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                      state->xcb_window, state->wm_protocols, XCB_ATOM_ATOM, 32,
                      1, &state->wm_delete_window);

  bread_log_debug("Mapping window");
  xcb_map_window(state->connection, state->xcb_window);
  bread_log_debug("Reapplying mask");
  xcb_change_window_attributes(state->connection, state->xcb_window, value_mask,
                               value_list);

  if (!bread_x11_ime_init(state))
    bread_log_error("XIM unavailable");

  if (window->min_width > 0 && window->min_height > 0) {
    xcb_size_hints_t hints = {
        .flags = XCB_ICCCM_SIZE_HINT_P_MIN_SIZE,
        .min_width = window->min_width,
        .min_height = window->min_height,
    };

    xcb_icccm_set_wm_normal_hints(state->connection, state->xcb_window, &hints);
  }

  bread_log_debug("Flushing X11 connection");
  xcb_flush(state->connection);

  if (!bread_x11_xkb_init(state)) {
    bread_log_fatal("Failed to initialize xkb");
    x11_state_cleanup(state);
    window->backend = null;
    return;
  }

  bread_log_debug("Setting running to true");
  state->running = true;
  state->focused = true;
}

//
//
//

/**
 * @brief Sets the minimum size of the window.
 *
 * @details Reads the window manager's normal hints, replaces the minimum-size
 * hint with @p width and @p height scaled to device pixels, and writes the
 * hints back. The stored logical minimum size on the window is updated too.
 *
 * @param window The window to set the minimum size of.
 * @param width The minimum width in logical pixels.
 * @param height The minimum height in logical pixels.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void x11_set_min_size(bread_window_t *window, u16 width, u16 height) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't set min size");
    return;
  }

  x11_state_t *state = window->backend;
  if (!state->connection) {
    bread_log_error("No X11 connection, can't set min size");
    return;
  }

  if (width == 0 && height == 0)
    return;

  xcb_get_property_cookie_t cookie =
      xcb_icccm_get_wm_normal_hints(state->connection, state->xcb_window);

  xcb_size_hints_t hints = {0};
  uint8_t got = xcb_icccm_get_wm_normal_hints_reply(state->connection, cookie,
                                                    &hints, null);

  if (got)
    hints.flags &= ~XCB_ICCCM_SIZE_HINT_P_MIN_SIZE;
  else
    hints.flags = 0;

  if (width > 0 || height > 0) {
    hints.flags |= XCB_ICCCM_SIZE_HINT_P_MIN_SIZE;
    if (width > 0)
      hints.min_width = (u16)((f32)width * state->scale + 0.5f);
    if (height > 0)
      hints.min_height = (u16)((f32)height * state->scale + 0.5f);
  }

  window->min_width = width;
  window->min_height = height;

  xcb_icccm_set_wm_normal_hints(state->connection, state->xcb_window, &hints);
  xcb_flush(state->connection);
}

//
//
//

/**
 * @brief Polls for events on the X11 window.
 *
 * @details Polls for events on the X11 window, and fires events for each XCB
 * event triggered.
 *
 * @param window The window to poll for events.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @see @ref bread_window_init()().
 */
static void x11_poll_events(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't poll events");
    return;
  }

  x11_state_t *state = window->backend;
  xcb_generic_event_t *event;
  while ((event = xcb_poll_for_event(state->connection))) {
    if (event->response_type == 0) {
      xcb_generic_error_t *error = (xcb_generic_error_t *)event;
      bread_log_error(
          "X11 error: response_type=%u, error_code=%u, "
          "sequence=%u, resource_id=%u, major_code=%u, minor_code=%u",
          error->response_type, error->error_code, error->sequence,
          error->resource_id, error->major_code, error->minor_code);
      free(event);
      continue;
    }

    if (bread_x11_ime_filter(state, event)) {
      free(event);
      continue;
    }

    u8 type = event->response_type & ~0x80;
    bread_log_debug("Got event of type %d", type);

    switch (type) {
    case XCB_CLIENT_MESSAGE: {
      bread_log_debug("Got client message");
      xcb_client_message_event_t *client_message =
          (xcb_client_message_event_t *)event;
      if (client_message->type == state->wm_protocols &&
          client_message->format == 32 &&
          client_message->data.data32[0] == state->wm_delete_window) {
        state->running = false;

        bread_event_t ev = {0};
        ev.type = BREAD_EVENT_WINDOW_CLOSE;
        bread_fire_event(state->window, &ev);
      }
    } break;

    case XCB_CONFIGURE_NOTIFY: {
      bread_log_debug("Got configure notify");
      xcb_configure_notify_event_t *cfg = (xcb_configure_notify_event_t *)event;

      u16 logical_width = state->scale > 0.0f
                              ? (u16)((f32)cfg->width / state->scale + 0.5f)
                              : cfg->width;
      u16 logical_height = state->scale > 0.0f
                               ? (u16)((f32)cfg->height / state->scale + 0.5f)
                               : cfg->height;

      if (state->width != logical_width || state->height != logical_height) {
        state->width = logical_width;
        state->height = logical_height;
        state->window->width = logical_width;
        state->window->height = logical_height;
        bread_event_t ev = {0};
        ev.type = BREAD_EVENT_WINDOW_RESIZE;
        ev.data.resize.width = logical_width;
        ev.data.resize.height = logical_height;
        bread_fire_event(state->window, &ev);
      }
    } break;

    case XCB_PROPERTY_NOTIFY: {
      xcb_property_notify_event_t *prop = (xcb_property_notify_event_t *)event;
      if (prop->window != state->screen->root ||
          prop->atom != XCB_ATOM_RESOURCE_MANAGER)
        break;

      f32 scale = x11_read_scale(state);
      if (scale == state->scale)
        break;

      state->scale = scale;

      u32 size[2] = {(u32)((f32)state->width * scale + 0.5f),
                     (u32)((f32)state->height * scale + 0.5f)};
      xcb_configure_window(state->connection, state->xcb_window,
                           XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                           size);

      x11_set_min_size(state->window, state->window->min_width,
                       state->window->min_height);

      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_WINDOW_RESIZE;
      ev.data.resize.width = state->width;
      ev.data.resize.height = state->height;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_KEY_PRESS: {
      bread_log_debug("Got key press");
      xcb_key_press_event_t *key = (xcb_key_press_event_t *)event;
      bread_x11_handle_key_press(state, key);

      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_KEY_PRESS;
      ev.data.key.key = bread_evdev_to_key(key->detail - 8);
      ev.data.key.raw_keycode = key->detail;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_KEY_RELEASE: {
      bread_log_debug("Got key release");
      xcb_key_release_event_t *key = (xcb_key_release_event_t *)event;
      bread_x11_handle_key_release(state, key);

      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_KEY_RELEASE;
      ev.data.key.key = bread_evdev_to_key(key->detail - 8);
      ev.data.key.raw_keycode = key->detail;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_BUTTON_PRESS: {
      bread_log_debug("Got button press");
      xcb_button_press_event_t *button = (xcb_button_press_event_t *)event;
      bread_x11_handle_button_press(state, button);

      if (button->detail == 4 || button->detail == 5) {
        bread_log_debug("Emitting mouse scroll");
        bread_event_t ev = {0};
        ev.type = BREAD_EVENT_MOUSE_SCROLL;
        ev.data.mouse_scroll.dx = 0.0;
        ev.data.mouse_scroll.dy = (button->detail == 4) ? 1.0 : -1.0;
        bread_fire_event(state->window, &ev);
        break;
      }

      bread_log_debug("Emitting mouse press");
      bread_mouse_button_t mouse_button = xcb_button_to_bread(button->detail);
      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_MOUSE_PRESS;
      ev.data.mouse_button.button = mouse_button;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_BUTTON_RELEASE: {
      bread_log_debug("Got button release");
      xcb_button_release_event_t *button = (xcb_button_release_event_t *)event;
      bread_x11_handle_button_release(state, button);
      if (button->detail == 4 || button->detail == 5)
        break;

      bread_mouse_button_t mouse_button = xcb_button_to_bread(button->detail);
      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_MOUSE_RELEASE;
      ev.data.mouse_button.button = mouse_button;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_MOTION_NOTIFY: {
      bread_log_debug("Got motion notify");
      xcb_motion_notify_event_t *motion = (xcb_motion_notify_event_t *)event;
      bread_x11_handle_motion(state, motion);

      bread_event_t ev = {0};
      ev.type = BREAD_EVENT_MOUSE_MOVE;
      ev.data.mouse_move.x = state->input.mouse_x;
      ev.data.mouse_move.y = state->input.mouse_y;
      bread_fire_event(state->window, &ev);
    } break;

    case XCB_DESTROY_NOTIFY: {
      bread_log_debug("Got destroy notify");
      state->running = false;
    } break;

    case XCB_SELECTION_REQUEST:
      bread_x11_clipboard_request(state,
                                  (xcb_selection_request_event_t *)event);
      break;

    case XCB_SELECTION_CLEAR:
      bread_x11_clipboard_clear(state, (xcb_selection_clear_event_t *)event);
      break;

    case XCB_FOCUS_IN:
      bread_x11_ime_focus(state, true);
      state->focused = true;
      break;

    case XCB_FOCUS_OUT:
      bread_x11_ime_focus(state, false);
      state->focused = false;
      break;

    default:
      bread_log_debug("Got unknown event");
      break;
    }

    free(event);
  }
}

//
//
//

/**
 * @brief Waits for events on the X11 window.
 *
 * @details Blocks on the connection's file descriptor for up to @p timeout_ms,
 * then drains all pending XCB events via @ref x11_poll_events(). A
 * @p timeout_ms of @c 0 skips the block and polls immediately.
 *
 * @param window The window to wait for events.
 * @param timeout_ms The maximum time to block, in milliseconds.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @see @ref x11_poll_events().
 */
static void x11_wait_events(bread_window_t *window, i32 timeout_ms) {
  x11_state_t *state = window->backend;
  if (!state) {
    bread_log_error("Missing values, can't wait for events");
    return;
  }

  struct pollfd fds = {
      .fd = xcb_get_file_descriptor(state->connection),
      .events = POLLIN,
  };

  if (timeout_ms > 0)
    poll(&fds, 1, timeout_ms);

  x11_poll_events(window);
}

//
//
//

/**
 * @brief Checks if the X11 window should close.
 *
 * @details Useful for an application's event loop, and it's designed with that
 * in mind.
 *
 * @param window The window to check.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return true if the window should close, false if not.
 */
static b32 x11_should_close(bread_window_t *window) {
  x11_state_t *state = window->backend;
  if (!state)
    return true;
  return !state->running;
}

//
//
//

/**
 * @brief Destroys the X11 window.
 *
 * @details Cleans up the X11 state with @ref x11_state_cleanup(), and sets the
 * window backend to null.
 *
 * @param window The window to destroy.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @see @ref bread_window_init()().
 */
static void x11_destroy(bread_window_t *window) {
  bread_log_debug("Destroying X11 window");
  x11_state_t *state = window->backend;
  if (!state) {
    bread_log_debug("Window already destroyed");
    return;
  }

  x11_state_cleanup(state);

  window->backend = null;
}

//
//
//

/**
 * @brief Gets the X11 surface.
 *
 * @details Which is the xcb window, and the xcb connection as void pointers.
 *
 * @param window The window to get the surface from.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return The surface of the X11 window as a bread surface.
 */
static bread_surface_t x11_get_surface(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't get surface");
    return (bread_surface_t){0};
  }

  bread_log_debug("Getting X11 surface");
  x11_state_t *state = window->backend;
  if (!state->connection) {
    bread_log_error("No X11 connection, can't get surface");
    return (bread_surface_t){0};
  }

  return (bread_surface_t){
      .handle = (void *)(uintptr_t)state->xcb_window,
      .display = state->connection,
  };
}

//
//
//

/**
 * @brief Sets the title of the X11 window.
 *
 * @details Updates the WM_NAME and the _NET_WM_NAME if available.
 *
 * @param window The window to set the title of.
 * @param title The title to set.
 *
 * @pre
 * - @c window must be valid and create by @ref bread_window_init().
 * - @c title must be a valid null-terminated C-String.
 */
static void x11_set_title(bread_window_t *window, const char *title) {
  x11_state_t *state = window->backend;
  if (!state || !state->connection)
    return;

  window->title = string_from_cstr(window->arena, title);
  if (!window->title || window->title->len == 0) {
    bread_log_error("Failed to set title, invalid title");
    return;
  }

  u64 len = window->title->len;
  xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                      state->xcb_window, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8,
                      len, title);

  if (state->net_wm_name != XCB_ATOM_NONE) {
    xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                        state->xcb_window, state->net_wm_name, XCB_ATOM_STRING,
                        8, len, title);
  }

  xcb_flush(state->connection);
}

//
//
//

/**
 * @brief Sets the class of the X11 window.
 *
 * @details Updates the WM_CLASS property from the class name.
 *
 * @param window The window to set the class of.
 * @param class_name The class to set.
 *
 * @pre
 * - @c window must be valid and created by @ref bread_window_init().
 * - @c class_name must be a valid null-terminated C-String.
 */
static void x11_set_class(bread_window_t *window, const char *class_name) {
  x11_state_t *state = window ? window->backend : null;
  if (!state || !state->connection || !class_name)
    return;

  string *wm_class = x11_wm_class(window->arena, class_name);
  xcb_change_property(state->connection, XCB_PROP_MODE_REPLACE,
                      state->xcb_window, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8,
                      wm_class->len, wm_class->base);
  xcb_flush(state->connection);
}

//
//
//

/**
 * @brief Sets the x11 clipboard.
 *
 * @details Forwards to @ref bread_x11_clipboard_set() when the window
 * has a backend.
 *
 * @param window The window to set the clipboard for.
 * @param text The text to copy, or null to clear.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 */
static void x11_clipboard_set(bread_window_t *window, const cstr *text) {
  if (window && window->backend)
    bread_x11_clipboard_set(window->backend, text);
}

//
//
//

/**
 * @brief Gets the x11 clipboard.
 *
 * @details Forwards to @ref bread_x11_clipboard_get() when the window
 * has a backend.
 *
 * @param window The window to read the clipboard for.
 *
 * @pre @c window must be valid and created by @ref bread_window_init().
 *
 * @return The clipboard text, or null when empty or unavailable.
 */
static const cstr *x11_clipboard_get(bread_window_t *window) {
  if (!window || !window->backend)
    return null;

  return bread_x11_clipboard_get(window->backend);
}

/**
 * @brief Get the X11 backend.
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
 * @param backend_type The backend type which is BREAD_BACKEND_X11.
 */
const bread_backend_vtable_t bread_x11_backend = {
    .init = x11_init,
    .poll_events = x11_poll_events,
    .wait_events = x11_wait_events,
    .should_close = x11_should_close,
    .destroy = x11_destroy,
    .get_surface = x11_get_surface,
    .set_title = x11_set_title,
    .set_class = x11_set_class,
    .set_min_size = x11_set_min_size,
    .clipboard_set = x11_clipboard_set,
    .clipboard_get = x11_clipboard_get,
    .backend_type = BREAD_BACKEND_X11,
};
#endif // !BREAD_X11
