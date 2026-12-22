#ifndef BREAD_WINDOW_H
#define BREAD_WINDOW_H

/*************************************************/

#include <bread/types.h>

/*************************************************/

/**
 * @brief Initializes a window.
 *
 * @details Initializes a window based on the target backend.
 *
 * @param window The window to initialize.
 *
 * @pre
 *  - @c window must be a valid pointer.
 *  - @c window must have a valid arena initialized and populated into the
 * struct.
 *  - @c window must have an initial width and height set.
 *
 *  @see @ref wayland_window_init() and @ref x11_window_init().
 */
void bread_window_init(bread_window_t *window);

//
//
//

/**
 * @brief Poll for window events.
 *
 * @details Polls for keyboard, mouse, close and resize events and fires them to
 * the @ref bread_event_callback passed on @ref
 * bread_window_set_event_callback().
 *
 * @param window The window to poll.
 *
 * @pre @c Window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see @ref bread_window_set_event_callback(), @ref wayland_poll_events(), @ref
 * x11_poll_events().
 */
void bread_window_poll(bread_window_t *window);

//
//
//

/**
 * @brief Waits for events on the window, blocking up to @p timeout_ms.
 * @details Blocks (without spinning) until the backend has an event or
 * @p timeout_ms elapses, then processes whatever events are pending. Use this
 * instead of a consumer-side sleep to avoid busy-waiting the event loop. A
 * @p timeout_ms of @c 0 is equivalent to @ref bread_window_poll().
 *
 * @param window The window to wait for events.
 * @param timeout_ms The maximum time to block, in milliseconds.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see @ref bread_window_poll().
 */
void bread_window_wait_events(bread_window_t *window, i32 timeout_ms);

//
//
//

/**
 * @brief Sets the window title
 *
 * @details Doesn't matter where you're calling this, and the window title will
 * be updated based on the target backend.
 *
 * @param window The window to set the title for.
 * @param title The title to set.
 *
 * @pre
 * - @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 * - @c title must be a valid pointer to a null-terminated C-String.
 *
 * @see @ref wayland_window_set_title() and @ref x11_window_set_title()
 */
void bread_window_set_title(bread_window_t *window, const cstr *title);

//
//
//

/**
 * @brief Sets the window class or app-id.
 *
 * @details Stores the class name on the window and updates the backend: the
 * Wayland app-id or the X11 WM_CLASS property. May be called before @ref
 * bread_window_init(), in which case the name is applied when the window is
 * created; otherwise the live window is updated. When never set, the class
 * defaults to the program name.
 *
 * @param window The window to set the class for.
 * @param class_name The class/app-id to set.
 *
 * @pre
 * - @c window must be a valid pointer, with @c arena initialized before
 * @ref bread_window_init().
 * - @c class_name must be a valid non-empty null-terminated C-string.
 *
 * @see @ref bread_window_set_title()
 */
void bread_window_set_class(bread_window_t *window, const cstr *class_name);

//
//
//

/**
 * @brief Sets the process name shown by system monitors and capture tools.
 *
 * @details On Linux rewrites @c argv[0] in place (truncated to its original
 * length) and sets the thread name with @c prctl(PR_SET_NAME) (truncated to
 * 15 bytes), so @c /proc/<pid>/cmdline and @c /proc/<pid>/comm identify the
 * program. Does not depend on a window and may be called before @ref
 * bread_window_init().
 *
 * @param name The process name to set.
 *
 * @pre @c name must be a valid non-empty null-terminated C-string.
 */
void bread_set_process_name(const cstr *name);

//
//
//

/**
 * @brief Sets the minimum size of the window.
 *
 * @details Doesn't matter where you're calling this, and the minimum size will
 * be updated accordingly.
 *
 * @param window The window to set the minimum size for.
 * @param width The minimum width of the window.
 * @param height The minimum height of the window.
 *
 * @pre
 * - @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 * - @c height and @c width can be 0, but then what's the point?
 */
void bread_window_set_min_size(bread_window_t *window, u16 width, u16 height);

//
//
//

/**
 * @brief Checks if the window should close.
 *
 * @details Useful for making a window event loop, and it's the expected way to
 * do so.
 *
 * @param window The window to check.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @return true if the window should close, false otherwise.
 *
 * @see @ref wayland_should_close() and @ref x11_should_close().
 */
b32 bread_window_should_close(bread_window_t *window);

//
//
//

/**
 * @brief Destroys a window.
 *
 * @details Fully cleans up the window and the target backend, although it
 * doesn't free the arena, so be sure to free it yourself, or don't, it's
 * mmap()'d so the kernel usually handles it.
 *
 * @param window The window to destroy.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see @ref wayland_destroy() and @ref x11_destroy().
 */
void bread_window_destroy(bread_window_t *window);

//
//
//

/**
 * @brief Clamps the sizes passed to the minimum size.
 *
 * @details If the passed sizes is smaller the minimum, it clamps it.
 *
 * @param window The window to clamp the size for.
 * @param width The width to clamp.
 * @param height The height to clamp.
 *
 * @pre
 * - @c window must be a valid pointer and properly initialized through @ref
 * - @c width and @c height must be valid pointers.
 */

void bread_window_clamp_size(bread_window_t *window, u32 *width, u32 *height);

//
//
//

/**
 * @brief Gets the surface of the window to render to.
 *
 * @param window The window to get the surface for.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @return The surface of the window, based on the target backend.
 *
 * @see @ref wayland_get_surface() and @ref x11_get_surface().
 */
bread_surface_t bread_window_get_surface(bread_window_t *window);

//
//
//

/**
 * @brief Gets the window's content scale.
 *
 * @details The number of drawable pixels per logical pixel. Window sizes,
 * resize events and pointer coordinates reported by bread are logical;
 * multiply them by this factor when sizing a pixel-sized drawable, and divide
 * a drawable's pixel size by it to lay out in logical units.
 *
 * On Wayland this is the compositor's preferred buffer scale for the window's
 * surface and updates when the compositor changes it. On X11 it is derived
 * from the Xft.dpi resource (Xft.dpi / 96.0) and is read once when the window
 * is created; it falls back to 1.0 when the resource is unset. Moving the
 * window to an output with a different X11 scale is not reflected until the
 * window is recreated.
 *
 * @param window The window to query.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @return The content scale in drawable pixels per logical pixel; 1.0 when
 * unscaled or unknown.
 *
 * @see bread_window_init()
 */
f32 bread_window_get_scale(bread_window_t *window);

//
//
//

/**
 * @brief Whether the window currently holds keyboard focus.
 * @details Tracks the backend's focus events: Wayland keyboard enter/leave and
 * X11 FocusIn/FocusOut. A window that was never focused reports `false` until
 * the first event, except that a freshly created window starts `true` so its
 * first frame can map the surface.
 *
 * @param window The window to query.
 * @return `true` while the window has keyboard focus.
 */
b32 bread_window_has_focus(bread_window_t *window);

//
//
//

/**
 * @brief Gets the backend type of the bread build.
 *
 * @details Which can be either @ref BREAD_BACKEND_WAYLAND or @ref
 * BREAD_BACKEND_X11.
 *
 * @return The backend type of the bread build.
 */
bread_backend_type_t bread_get_backend_type(void);

//
//
//

/**
 * @brief Sets the window's clipboard text.
 *
 * @details Copies @c text into the backend's clipboard, taking ownership of the
 * selection. Passing null or an empty string clears it.
 *
 * @param window The window to set the clipboard for.
 * @param text The text to copy, or null to clear.
 *
 * @pre @c window must be a valid pointer and properly initialized through
 * @ref bread_window_init().
 */
void bread_clipboard_set(bread_window_t *window, const cstr *text);

//
//
//

/**
 * @brief Reads the window's clipboard text.
 *
 * @details Returns the text currently on the clipboard, owned by the window and
 * valid until the next call or @ref bread_window_destroy(). While the window
 * owns the selection its own copy is returned; otherwise it is fetched from the
 * selection owner.
 *
 * @param window The window to read the clipboard for.
 *
 * @pre @c window must be a valid pointer and properly initialized through
 * @ref bread_window_init().
 *
 * @return The clipboard text, or null when it is empty or unavailable.
 */
const cstr *bread_clipboard_get(bread_window_t *window);

//
//
//

/**
 * @brief Get the current input state of the window.
 *
 * @details Usually used if you think getting inputs through BREAD_EVENT isn't
 * good enough.
 *
 * @param window The window to get the input state for.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init(), and you must have polled the window through @ref
 * bread_window_poll() at least once.
 *
 * @return The input state of the window.
 */
bread_input_state_t bread_window_get_input(bread_window_t *window);

//
//
//

/**
 * @brief Enables text input for the window.
 *
 * @details Enables text input for the window and anchors the IME candidate
 * window at the caret rectangle. Call while a text field is focused (when the
 * rectangle changes or input is first enabled). On Wayland the rectangle is
 * retained and re-applied when the surface regains focus. On X11 this sets the
 * XIM input-context focus and moves the preedit window to (x, y); width and
 * height are unused.
 *
 * @param window The window to enable text input for.
 * @param x The caret rectangle x, in logical coordinates.
 * @param y The caret rectangle y, in logical coordinates.
 * @param w The caret rectangle width, in logical coordinates.
 * @param h The caret rectangle height, in logical coordinates.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see bread_window_text_input_disable()
 */
void bread_window_text_input_enable(bread_window_t *window, f32 x, f32 y, f32 w,
                                    f32 h);

//
//
//

/**
 * @brief Disables text input for the window.
 *
 * @details Disables text input and clears the retained caret rectangle and
 * surrounding text. On Wayland this disables the seat's text input; on X11 it
 * unsets the XIM input-context focus..
 *
 * @param window The window to disable text input for.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see bread_window_text_input_enable()
 */
void bread_window_text_input_disable(bread_window_t *window);

//
//
//

/**
 * @brief Sets the text surrounding the cursor for the compositor's IME.
 *
 * @details Sends the editing buffer, excluding any preedit text, together
 * with the caret and selection anchor as byte offsets. Call this while text
 * input is enabled and whenever the buffer, caret, or selection changes,
 * including after applying an IME commit or delete. The text is retained and
 * re-sent when the surface regains focus. Wayland only; the X11 backend has no
 * equivalent and does nothing.
 *
 * @param window The window to report surrounding text for.
 * @param text The editing buffer, excluding preedit, in UTF-8.
 * @param cursor The caret byte offset into @p text.
 * @param anchor The selection anchor byte offset into @p text; equal to
 * @p cursor when there is no selection.
 *
 * @pre @c window must be a valid pointer and properly initialized through @ref
 * bread_window_init().
 *
 * @see bread_window_text_input_enable()
 */
void bread_window_text_input_set_surrounding(bread_window_t *window,
                                             const cstr *text, u32 cursor,
                                             u32 anchor);

//
//
//

/**
 * @brief Sets the purpose and hints of the text input being edited.
 *
 * @details Tells the input method what kind of text is being edited, so it can
 * choose a layout, avoid learning sensitive data, or disable suggestions. The
 * values are retained and re-sent whenever text input is (re)enabled or the
 * compositor acknowledges a stale state, so calling this per frame is free: an
 * unchanged pair does nothing.
 *
 * @param window The window.
 * @param purpose What the text is for, see @ref bread_text_purpose_t.
 * @param hints A bitmask of @ref bread_text_hint_t values.
 *
 * @pre The window is valid.
 *
 * @see bread_window_text_input_enable
 */
void bread_window_text_input_set_content_type(bread_window_t *window,
                                              bread_text_purpose_t purpose,
                                              u32 hints);

#endif // !BREAD_WINDOW_H
