/*************************************************/

#if defined(__linux__)
#include <string.h>
#include <sys/prctl.h>
#endif

#include <htils/assert.h>
#include <htils/basictypes.h>

#include <bread/input.h>
#include <bread/log.h>
#include <bread/types.h>
#include <bread/window.h>

#ifdef BREAD_WAYLAND
#include <bread/wayland/wayland.h>
#include <bread/wayland/wayland_input.h>
extern const bread_backend_vtable_t bread_wayland_backend;
#endif

#ifdef BREAD_X11
#include <bread/x11/x11.h>
#include <bread/x11/x11_input.h>
extern const bread_backend_vtable_t bread_x11_backend;
#endif

#if defined(__linux__)
extern char *program_invocation_name;
extern char *program_invocation_short_name;
#endif

/*************************************************/

/**
 * @brief Gets the backend vtable for the current build.
 *
 * @details Returns the wayland or x11 vtable only when all of its required
 * functions are set, otherwise null.
 *
 * @return The backend vtable, or null when the backend is incomplete.
 */
static const bread_backend_vtable_t *get_backend_vtable(void) {
#if BREAD_WAYLAND
  if (!bread_wayland_backend.destroy || !bread_wayland_backend.init ||
      !bread_wayland_backend.poll_events ||
      !bread_wayland_backend.should_close || !bread_wayland_backend.set_title ||
      !bread_wayland_backend.set_class || !bread_wayland_backend.set_min_size ||
      !bread_wayland_backend.get_surface)
    return null;

  return &bread_wayland_backend;
#elif BREAD_X11
  if (!bread_x11_backend.destroy || !bread_x11_backend.init ||
      !bread_x11_backend.poll_events || !bread_x11_backend.should_close ||
      !bread_x11_backend.set_title || !bread_x11_backend.set_class ||
      !bread_x11_backend.set_min_size || !bread_x11_backend.get_surface)
    return null;

  return &bread_x11_backend;
#else
#error "No windowing system defined, what are you using?"
#endif
}

//
//
//

void bread_window_init(bread_window_t *window) {
  if (!window) {
    bread_log_error("Missing values, can't init window");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't init window");
    return;
  }

  if (!window->class)
    window->class = string_from_cstr(window->arena, htils_progname());

  bread_log_debug("Initializing window");
  backend_vtable->init(window);
  if (!window->backend) {
    bread_log_fatal("Backend initialization failed.");
    return;
  }
  bread_cursor_init(window);
}

void bread_window_set_title(bread_window_t *window, const cstr *title) {
  if (!window || !window->backend || !title) {
    bread_log_error("Missing values, can't set title");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't set title");
    return;
  }

  bread_log_debug("Setting window title to '%s'", title);
  backend_vtable->set_title(window, title);
}

void bread_window_set_class(bread_window_t *window, const cstr *class_name) {
  if (!window || !window->arena || !class_name || class_name[0] == '\0') {
    bread_log_error("Missing values, can't set class");
    return;
  }

  window->class = string_from_cstr(window->arena, class_name);
  if (!window->class || window->class->len == 0) {
    bread_log_error("Failed to set class, invalid class");
    return;
  }

  if (!window->backend)
    return;

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't set class");
    return;
  }

  bread_log_debug("Setting window class to '%s'", class_name);
  backend_vtable->set_class(window, class_name);
}

void bread_set_process_name(const cstr *name) {
  if (!name || name[0] == '\0') {
    bread_log_error("Missing values, can't set process name");
    return;
  }

  bread_log_debug("Setting process name to '%s'", name);

#if defined(__linux__)
  if (prctl(PR_SET_NAME, name, 0, 0, 0) != 0)
    bread_log_error("Failed to set thread name");

  if (!program_invocation_name)
    return;

  size_t max = strlen(program_invocation_name);
  if (max == 0)
    return;

  size_t len = strlen(name);
  if (len > max)
    len = max;

  memcpy(program_invocation_name, name, len);
  program_invocation_name[len] = '\0';

  const cstr *slash = strrchr(program_invocation_name, '/');
  program_invocation_short_name =
      (char *)(slash ? slash + 1 : program_invocation_name);
#else
  (void)name;
#endif
}

void bread_window_set_min_size(bread_window_t *window, u16 width, u16 height) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't set min size");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't set min size");
    return;
  }

  bread_log_debug("Setting window min size to %ux%u", width, height);
  backend_vtable->set_min_size(window, width, height);
}

void bread_window_poll(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't poll");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't poll");
    return;
  }

  backend_vtable->poll_events(window);
}

void bread_window_wait_events(bread_window_t *window, i32 timeout_ms) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't wait for events");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_error("Missing backend vtable, can't wait for events");
    return;
  }

  backend_vtable->wait_events(window, timeout_ms);
}

b32 bread_window_should_close(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't check if should close");
    return false;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't check if should close");
    return false;
  }

  return backend_vtable->should_close(window);
}

void bread_window_destroy(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't destroy window");
    return;
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't destroy window");
    return;
  }

  bread_log_debug("Destroying window");
  bread_cursor_cleanup(window);
  backend_vtable->destroy(window);
}

void bread_window_clamp_size(bread_window_t *window, u32 *width, u32 *height) {
  if (!window || !width || !height) {
    bread_log_error("Missing values, can't clamp size");
    return;
  }

  bread_log_debug("Clamping window size");
  if (*width < window->min_width)
    *width = window->min_width;
  if (*height < window->min_height)
    *height = window->min_height;
}

bread_surface_t bread_window_get_surface(bread_window_t *window) {
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't get surface");
    return (bread_surface_t){0};
  }

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't get surface");
    return (bread_surface_t){0};
  }

  bread_log_debug("Getting surface");
  return backend_vtable->get_surface(window);
}

bread_input_state_t bread_window_get_input(bread_window_t *window) {
  bread_input_state_t empty = {0};
  if (!window || !window->backend) {
    bread_log_error("Missing values, can't get input state");
    return empty;
  }

#if BREAD_WAYLAND
  bread_log_debug("Getting input state for wayland");
  wl_state_t *state = window->backend;
  return state->input;
#elif BREAD_X11
  bread_log_debug("Getting input state for x11");
  x11_state_t *state = window->backend;
  return state->input;
#endif
}

f32 bread_window_get_scale(bread_window_t *window) {
  if (!window || !window->backend)
    return 1.0f;

#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  return state->output_scale > 0 ? (f32)state->output_scale : 1.0f;
#elif BREAD_X11
  x11_state_t *state = window->backend;
  return state->scale > 0.0f ? state->scale : 1.0f;
#endif
}

b32 bread_window_has_focus(bread_window_t *window) {
  if (!window || !window->backend)
    return false;
#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  return state->focused;
#elif BREAD_X11
  x11_state_t *state = window->backend;
  return state->focused;
#endif
}

bread_backend_type_t bread_get_backend_type(void) {
  bread_log_debug("Getting backend type");

  const bread_backend_vtable_t *backend_vtable = get_backend_vtable();
  if (!backend_vtable) {
    bread_log_fatal("No backend vtable, can't get backend type");
    return BREAD_BACKEND_UNKNOWN;
  }

  return backend_vtable->backend_type;
}

void bread_clipboard_set(bread_window_t *window, const cstr *text) {
  if (!window || !window->backend)
    return;
  const bread_backend_vtable_t *vt = get_backend_vtable();
  if (vt && vt->clipboard_set)
    vt->clipboard_set(window, text);
}

const cstr *bread_clipboard_get(bread_window_t *window) {
  if (!window || !window->backend)
    return null;
  const bread_backend_vtable_t *vt = get_backend_vtable();
  if (!vt || !vt->clipboard_get)
    return null;
  return vt->clipboard_get(window);
}

void bread_window_text_input_enable(bread_window_t *window, f32 x, f32 y, f32 w,
                                    f32 h) {
  if (!window || !window->backend)
    return;
#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  bread_wayland_text_input_enable(state, x, y, w, h);
#elif BREAD_X11
  x11_state_t *state = window->backend;
  bread_x11_text_input_enable(state, x, y, w, h);
#endif
}

void bread_window_text_input_disable(bread_window_t *window) {
  if (!window || !window->backend)
    return;
#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  bread_wayland_text_input_disable(state);
#elif BREAD_X11
  x11_state_t *state = window->backend;
  bread_x11_text_input_disable(state);
#endif
}

void bread_window_text_input_set_surrounding(bread_window_t *window,
                                             const cstr *text, u32 cursor,
                                             u32 anchor) {
  if (!window || !window->backend)
    return;
#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  bread_wayland_text_input_set_surrounding(state, text, cursor, anchor);
#elif BREAD_X11
  (void)text;
  (void)cursor;
  (void)anchor;
#endif
}

void bread_window_text_input_set_content_type(bread_window_t *window,
                                              bread_text_purpose_t purpose,
                                              u32 hints) {
  if (!window || !window->backend)
    return;

#if BREAD_WAYLAND
  wl_state_t *state = window->backend;
  bread_wayland_text_input_set_content_type(state, (u32)purpose, hints);
#elif BREAD_X11
  (void)purpose;
  (void)hints;
#endif
}
