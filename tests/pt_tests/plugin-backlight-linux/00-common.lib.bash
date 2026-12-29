pt_require_tools mktemp

main_fifo_file=./tmp-fifo-main
xxx_ctl_fifo_file=./tmp-fifo-mock-udev-ctl

xxx_dev_dir=
xxx_dev_dir_2=

xxx_begin_testcase() {
    local extra_opts=$1

    pt_testcase_begin
    pt_add_fifo "$main_fifo_file"
    pt_add_fifo "$xxx_ctl_fifo_file"

    xxx_dev_dir=$(mktemp -d) || pt_fail "'mktemp -d failed"
    pt_add_dir_to_remove "$xxx_dev_dir"
    pt_add_file_to_remove "$xxx_dev_dir"/brightness
    pt_add_file_to_remove "$xxx_dev_dir"/max_brightness

    xxx_dev_dir_2=$(mktemp -d) || pt_fail "'mktemp -d failed"
    pt_add_dir_to_remove "$xxx_dev_dir_2"
    pt_add_file_to_remove "$xxx_dev_dir_2"/brightness
    pt_add_file_to_remove "$xxx_dev_dir_2"/max_brightness

    local syspath_filter_opts=
    if [[ $2 == --with-syspath-filter ]]; then
        syspath_filter_opts="syspath = '$xxx_dev_dir',"
    fi

    pt_write_widget_file <<__EOF__
f = assert(io.open('$main_fifo_file', 'w'))
f:setvbuf('line')
f:write('init\n')
function my_event_func() end
x = dofile('$PT_SOURCE_DIR/plugins/backlight-linux/backlight-linux.lua')
widget = x.widget{
    cb = function(t)
        if t == nil then
            f:write('cb nil\n')
        else
            f:write(string.format('cb %d\n', t * 100))
        end
    end,
    event = my_event_func,
    $syspath_filter_opts
    $extra_opts
}

widget.plugin = '$PT_BUILD_DIR/tests/plugin-udev-mock.so'
widget.opts = widget.opts or {}
widget.opts.ctl_fifo_path = '$xxx_ctl_fifo_file'

assert(widget.event == my_event_func)
__EOF__
    pt_spawn_luastatus
    exec {pfd}<"$main_fifo_file"
    exec {pfd_ctl}>"$xxx_ctl_fifo_file"
    pt_expect_line 'init' <&$pfd
}

xxx_write_values() {
    printf '%s\n' "$1" > "$xxx_dev_dir"/brightness || pt_fail 'cannot write file'
    printf '%s\n' "$2" > "$xxx_dev_dir"/max_brightness || pt_fail 'cannot write file'
}

xxx_write_values_2nd() {
    printf '%s\n' "$1" > "$xxx_dev_dir_2"/brightness || pt_fail 'cannot write file'
    printf '%s\n' "$2" > "$xxx_dev_dir_2"/max_brightness || pt_fail 'cannot write file'
}

xxx_end_testcase() {
    pt_kill_luastatus
    pt_close_fd "$pfd"
    pt_close_fd "$pfd_ctl"
    pt_testcase_end
}
