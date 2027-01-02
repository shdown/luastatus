pt_require_tools mktemp

# Create temp dir
xxx_tmp_dir=$(mktemp -d) || pt_fail "'mktemp -d failed"
pt_add_dir_to_remove "$xxx_tmp_dir"

# Set up cleanup
xxx_file_linked_to=$xxx_tmp_dir/my_file
xxx_symlink=$xxx_tmp_dir/my_symlink

pt_add_file_to_remove "$xxx_file_linked_to"
pt_add_file_to_remove "$xxx_symlink"

# Create the file if does not exist
pt_check touch "$xxx_file_linked_to"

# Make a symlink
pt_check rm -f "$xxx_symlink"
pt_check ln -s "$xxx_file_linked_to" "$xxx_symlink"

pt_testcase_begin

pt_add_fifo "$main_fifo_file"
pt_write_widget_file <<__EOF__
f = assert(io.open('$main_fifo_file', 'w'))
f:setvbuf('line')
f:write('init\n')

function my_assert(msg1, v, msg2)
    if not v then
        msg2 = msg2 or 'assertion failed'
        full_msg = string.format('my_assert(msg1="%s"): %s', msg1, msg2)
        error(full_msg)
    end
    return v
end

function array_contains(a, needle)
    for _, elem in ipairs(a) do
        if elem == needle then
            return true
        end
    end
    return false
end

function test_stat_on_symlink(descr, ...)
    local filetype = my_assert(descr, luastatus.plugin.stat('$xxx_symlink', ...))
    local nofollow = ...
    local expected_filetype = nofollow and 'symlink' or 'regular'
    if filetype ~= expected_filetype then
        error(string.format('%s: expected type "%s", got "%s"', descr, expected_filetype, filetype))
    end
end

widget = {
    plugin = '$PT_BUILD_DIR/plugins/timer/plugin-timer.so',
    opts = {
        period = 1.0,
    },
    cb = function(t)
        if t ~= 'hello' then
            return
        end

        -- stat(path) by default follows symlinks
        test_stat_on_symlink('stat nofollow=(default)')

        -- stat(path, false) also follows symlinks
        test_stat_on_symlink('stat nofollow=false', false)

        -- stat(path, true) does *NOT* follow symlinks
        test_stat_on_symlink('stat nofollow=true', true)

        f:write('ok\n')
    end,
}
__EOF__
pt_spawn_luastatus
exec {pfd}<"$main_fifo_file"
pt_expect_line 'init' <&$pfd

pt_expect_line 'ok' <&$pfd

pt_close_fd "$pfd"
pt_testcase_end
