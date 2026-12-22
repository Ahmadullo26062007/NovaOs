# NovaOS sysdeps for mlibc (based on mlibc's sysdeps/demo template).
sysdep_supported_options = {
	'posix': true,
	'glibc': true,
}

rtld_sources += files('generic.cpp')
rtld_include_dirs += include_directories('include')

libc_sources += files(
	'entry.cpp',
	'generic.cpp',
	'thread.cpp',
	'thread.S',
)
libc_include_dirs += include_directories('include')

if not no_headers
	install_headers(
		'include/nova/syscall.h',
		subdir: 'nova',
	)
endif

if not headers_only
	crt = custom_target('crt1',
		build_by_default: true,
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'crt1.S',
		output: 'crt1.o',
		install: true,
		install_dir: get_option('libdir')
	)
endif
