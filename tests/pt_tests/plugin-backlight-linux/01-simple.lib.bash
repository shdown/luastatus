xxx_begin_testcase 'timeout = 1.0'
using_measure

# Simple test case
xxx_write_values '71' '142'
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir'}" >&$pfd_ctl
pt_expect_line 'cb 50' <&$pfd

# Timeout
measure_start

pt_expect_line 'cb nil' <&$pfd
measure_check_ms 1000

# Another simple test case
xxx_write_values '320' '1000'
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir'}" >&$pfd_ctl
pt_expect_line 'cb 32' <&$pfd

# Unexpected content in files
xxx_write_values '' ''
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir'}" >&$pfd_ctl
pt_expect_line 'cb nil' <&$pfd

# Another timeout
pt_expect_line 'cb nil' <&$pfd
measure_check_ms 1000

# Second device
xxx_write_values_2nd '56' '224'
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir_2'}" >&$pfd_ctl
pt_expect_line 'cb 25' <&$pfd

xxx_end_testcase
