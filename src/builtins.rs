//! Functions implemented in C in the runtime, one line each.
//!
//! All parameters are borrowed. The C function receives them by value, then an
//! out-pointer if the result is an `Option` or `Result` (returning whether it
//! holds a value), then the line and column for panics.
//!
//! A program may define a function with one of these names; its own wins.

use crate::hir::{IntTy, Ty};
use std::sync::LazyLock;

pub struct Native {
    pub name: &'static str,
    pub params: Vec<Ty>,
    pub ret: Ty,
}

pub static NATIVES: LazyLock<Vec<Native>> = LazyLock::new(|| {
    let int = || Ty::Int(IntTy::INT);
    let bool_ty = || Ty::Bool;
    let float = || Ty::Float(64);
    let texts = || Ty::List(Box::new(Ty::Str));
    let option = |t| Ty::Option(Box::new(t));
    let result = |t| Ty::Result(Box::new(t));
    let f = |name, params, ret| Native { name, params, ret };
    vec![
        // The outside world
        f("input", vec![Ty::Str], option(Ty::Str)),
        f("args", vec![], texts()),
        f("read_file", vec![Ty::Str], result(Ty::Str)),
        f("write_file", vec![Ty::Str, Ty::Str], result(Ty::Nothing)),
        f("file_exists", vec![Ty::Str], Ty::Bool),
        f("clock", vec![], float()),
        f("time_ns", vec![], int()),
        f("random", vec![int(), int()], int()),
        f("env", vec![Ty::Str], option(Ty::Str)),
        f("sleep_ms", vec![int()], Ty::Nothing),
        f("exit_code", vec![int()], Ty::Nothing),
        f("file_append", vec![Ty::Str, Ty::Str], result(Ty::Nothing)),
        f("file_delete", vec![Ty::Str], result(Ty::Nothing)),
        f("list_dir", vec![Ty::Str], result(texts())),
        // Text & bytes
        f("pack_u32_le", vec![int()], Ty::Str),
        f("read_u32_le", vec![Ty::Str, int()], option(int())),
        f("byte_at", vec![Ty::Str, int()], int()),
        f("char_from", vec![int()], Ty::Str),
        f("parse_hex", vec![Ty::Str], option(int())),
        f("to_hex", vec![int()], Ty::Str),
        // Networking & HTTP
        f("tcp_listen", vec![int()], result(int())),
        f("tcp_listen_local", vec![int()], result(int())),
        f("tcp_accept", vec![int()], result(int())),
        f("tcp_connect", vec![Ty::Str, int()], result(int())),
        f("tcp_send", vec![int(), Ty::Str], result(int())),
        f("tcp_recv", vec![int(), int()], result(Ty::Str)),
        f("tcp_close", vec![int()], Ty::Nothing),
        f("http_get", vec![Ty::Str], result(Ty::Str)),
        f("http_reply", vec![int(), int(), Ty::Str, Ty::Str], result(int())),
        f("http_send_file", vec![int(), Ty::Str, Ty::Str], result(int())),
        // Atomics & Channels
        f("atomic_new", vec![int()], int()),
        f("atomic_load", vec![int()], int()),
        f("atomic_store", vec![int(), int()], Ty::Nothing),
        f("atomic_add", vec![int(), int()], int()),
        f("atomic_free", vec![int()], Ty::Nothing),
        f("chan_new", vec![], int()),
        f("chan_send", vec![int(), Ty::Str], Ty::Nothing),
        f("chan_recv", vec![int()], option(Ty::Str)),
        f("chan_close", vec![int()], Ty::Nothing),
        f("chan_free", vec![int()], Ty::Nothing),
        f("gpu_device", vec![], Ty::Str),
        f("render_julia", vec![int(), int(), int(), int(), int(), bool_ty()], result(Ty::Str)),
        // Native raster images
        f("image_open", vec![Ty::Str], result(Ty::Str)),
        f("image_save_png", vec![Ty::Str, Ty::Str], result(Ty::Nothing)),
        f("image_transform", vec![Ty::Str, int(), bool_ty()], Ty::Str),
        f("image_grade", vec![Ty::Str, int(), int(), int(), int()], Ty::Str),
        f("image_thumbnail", vec![Ty::Str, int()], Ty::Str),
        f("ui_image_path", vec![int(), bool_ty()], Ty::Str),
        f("ui_photo", vec![int(), Ty::Str], Ty::Nothing),
        // What `app` and `view` turn into; see src/ui.rs
        f("view_open", vec![Ty::Str, float(), float(), bool_ty()], Ty::Nothing),
        f("view_frame", vec![], bool_ty()),
        f("view_shut", vec![], Ty::Nothing),
        f("view_begin", vec![int(), int(), Ty::Str, Ty::Str], Ty::Nothing),
        f("view_end", vec![], Ty::Nothing),
        f("view_num", vec![int(), float()], Ty::Nothing),
        f("view_color", vec![int(), int()], Ty::Nothing),
        f("view_flag", vec![int(), bool_ty()], Ty::Nothing),
        f("view_style", vec![int()], Ty::Nothing),
        f("view_event", vec![int(), Ty::Str], bool_ty()),
        f("view_tick", vec![int(), float()], bool_ty()),
        f("view_input", vec![Ty::Str], Ty::Str),
        f("view_slide", vec![float(), float(), float(), float()], float()),
        f("view_slide_int", vec![int(), float(), float(), float()], int()),
        f("pointer_x", vec![], float()),
        f("pointer_y", vec![], float()),
        f("app_pointer_x", vec![], float()),
        f("app_pointer_y", vec![], float()),
        f("drag_x", vec![], float()),
        f("drag_y", vec![], float()),
        f("view_draw", vec![int(), float(), float(), float(), float(), float(), float(), float(), int()], Ty::Nothing),
        f("view_word", vec![int(), Ty::Str], Ty::Nothing),
        f("app_minimize", vec![], Ty::Nothing),
        f("app_maximize", vec![], Ty::Nothing),
        f("app_close", vec![], Ty::Nothing),
        f("app_maximized", vec![], bool_ty()),
        f("app_focused", vec![], bool_ty()),
        f("app_width", vec![], float()),
        f("app_height", vec![], float()),
        f("app_time", vec![], float()),
        // Native Desktop UI & Audio
        f("ui_app_window", vec![Ty::Str, Ty::Str, int(), int()], Ty::Nothing),
        f("ui_web_open", vec![int(), Ty::Str], Ty::Bool),
        f("ui_web_next", vec![], option(Ty::Str)),
        f("ui_web_send", vec![Ty::Str], Ty::Bool),
        f("ui_fps", vec![int(), int()], Ty::Nothing),
        f("ui_ease", vec![float(), int()], float()),
        f("ui_draw_begin", vec![int(), int(), int(), int()], Ty::Nothing),
        f("ui_draw_end", vec![int()], Ty::Nothing),
        f("ui_draw_line", vec![int(), float(), float(), float(), float(), float(), int()], Ty::Nothing),
        f("ui_draw_disc", vec![int(), float(), float(), float(), int()], Ty::Nothing),
        f("ui_draw_triangle", vec![int(), float(), float(), float(), float(), float(), float(), int()], Ty::Nothing),
        f("ui_surface", vec![int(), int(), int(), int()], Ty::Nothing),
        f("ui_style", vec![int(), int(), int(), int(), int()], Ty::Nothing),
        f("ui_pixels", vec![int(), Ty::Str, int(), int()], Ty::Nothing),
        f("ui_layout", vec![int(), int(), int()], Ty::Nothing),
        f("ui_window", vec![Ty::Str, int(), int()], int()),
        f("ui_label", vec![int(), Ty::Str, int(), int(), int(), int()], int()),
        f("ui_button", vec![int(), Ty::Str, int(), int(), int(), int()], int()),
        f("ui_input", vec![int(), Ty::Str, int(), int(), int(), int()], int()),
        f("ui_list", vec![int(), int(), int(), int(), int()], int()),
        f("ui_list_clear", vec![int()], Ty::Nothing),
        f("ui_list_add", vec![int(), Ty::Str], Ty::Nothing),
        f("ui_list_sel", vec![int()], int()),
        f("ui_set_text", vec![int(), Ty::Str], Ty::Nothing),
        f("ui_get_text", vec![int()], Ty::Str),
        f("ui_poll", vec![], int()),
        f("audio_play", vec![Ty::Str], bool_ty()),
        f("audio_pause", vec![], Ty::Nothing),
        f("audio_resume", vec![], Ty::Nothing),
        f("audio_stop", vec![], Ty::Nothing),
        f("audio_volume", vec![int()], Ty::Nothing),
        // JSON
        f("json_get", vec![Ty::Str, Ty::Str], option(Ty::Str)),
        f("json_escape", vec![Ty::Str], Ty::Str),
        // Text
        f("parse_int", vec![Ty::Str], option(int())),
        f("parse_float", vec![Ty::Str], option(float())),
        f("split", vec![Ty::Str, Ty::Str], texts()),
        f("lines", vec![Ty::Str], texts()),
        f("join", vec![texts(), Ty::Str], Ty::Str),
        f("trim", vec![Ty::Str], Ty::Str),
        f("lower", vec![Ty::Str], Ty::Str),
        f("upper", vec![Ty::Str], Ty::Str),
        f("replace", vec![Ty::Str, Ty::Str, Ty::Str], Ty::Str),
        f("slice", vec![Ty::Str, int(), int()], Ty::Str),
        f("strip_prefix", vec![Ty::Str, Ty::Str], option(Ty::Str)),
        f("contains", vec![Ty::Str, Ty::Str], Ty::Bool),
        f("starts_with", vec![Ty::Str, Ty::Str], Ty::Bool),
        f("ends_with", vec![Ty::Str, Ty::Str], Ty::Bool),
    ]
});
