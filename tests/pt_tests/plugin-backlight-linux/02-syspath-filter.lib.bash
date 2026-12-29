xxx_begin_testcase 'timeout = 5.0' --with-syspath-filter
using_measure

xxx_write_values_2nd '0' '100'

xxx_write_values '71' '142'
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir'}" >&$pfd_ctl
pt_expect_line 'cb 50' <&$pfd

xxx_write_values '40' '800'
printf '%s\n' "return {what='event', syspath='$xxx_dev_dir_2'}" >&$pfd_ctl
pt_expect_line 'cb nil' <&$pfd

xxx_end_testcase
