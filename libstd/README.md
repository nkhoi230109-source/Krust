# Krust `libstd/` — Standard C, POSIX, and SDL3 Bindings

Bindings for the **C standard library (C99/C11)**, **POSIX.1-2017**, essential **Linux glibc** extensions, and basic **SDL3** support. All struct sizes, alignments, field offsets, and constant values were probed and verified directly against **Linux x86_64 glibc (LP64)** and **SDL 3.4.22** headers.

## Usage

```bash
# Import the entire C + POSIX umbrella module
krustc app.kr -I libstd -o app
# In app.kr: import "std.kr";

# Or import only the modules you need
#   import "libc/stdio.kr";
#   import "posix/socket.kr";

# SDL3 is kept separate so non-GUI programs never link libSDL3
# In app.kr: import "sdl3.kr";
krustc game.kr -I libstd -O2 -o game
```

Linker flags (`-lc`, `-lm`, `-lpthread`, `-ldl`, `-lSDL3`) are emitted automatically by each module's `#[link("...")]` attribute.

## Module Catalog

### `libstd/libc/` (Standard C)

| Module | Equivalent C Header(s) | Key Exports |
| :--- | :--- | :--- |
| `types.kr` | `<stddef.h>`, `<stdint.h>`, `<sys/types.h>` | `c_*`, `size_t`, `ssize_t`, `ptrdiff_t`, `intptr_t`, `off_t`, `pid_t`, `uid_t`, `gid_t`, `mode_t`, `time_t`, `SEEK_*` |
| `limits.kr` | `<limits.h>` | `CHAR_BIT`, `INT_*`, `LONG_*`, `LLONG_*`, `SIZE_MAX`, `SSIZE_MAX`, `PATH_MAX`, `NAME_MAX`, `PIPE_BUF` |
| `float.kr` | `<float.h>` | `FLT_*`, `DBL_*` |
| `errno.kr` | `<errno.h>` | `errno()`, `set_errno()`, `EPERM` .. `EHWPOISON` |
| `ctype.kr` | `<ctype.h>` | `isalnum` .. `isxdigit`, `tolower`, `toupper`, `isascii`, `toascii` |
| `string.kr` | `<string.h>`, `<strings.h>` | `memcpy`, `memmove`, `memset`, `memcmp`, `memchr`, `strlen`, `strcmp`, `strtok_r`, `strdup`, `strerror`, `strerror_r` |
| `stdlib.kr` | `<stdlib.h>` | `malloc`/`calloc`/`realloc`/`free`, `aligned_alloc`, `posix_memalign`, `exit`/`abort`, `getenv`/`setenv`, `strtol`/`strtod`, `qsort`/`bsearch`, `div`/`ldiv`, `mkstemp`, `realpath` |
| `stdio.kr` | `<stdio.h>` | `FILE`, `fpos_t`, `stdin`/`stdout`/`stderr`, `fopen`/`fmemopen`/`open_memstream`/`fread`/`fwrite`/`fseek`, `printf`/`fprintf`/`snprintf`/`vsnprintf`/`sscanf`/`fscanf`, `getline`, `popen` |
| `math.kr` | `<math.h>` (`#[link("m")]`) | Full `f64` & `f32` math functions, `M_*` constants, `isnan_*`/`isinf_*`/`isfinite_*` helpers |
| `time.kr` | `<time.h>`, `<sys/time.h>` | `timespec`, `timeval`, `itimerspec`, `itimerval`, `tm`, `clock_gettime`, `nanosleep`, `gmtime_r`, `localtime_r`, `strftime`, `timer_*` |
| `signal.kr` | `<signal.h>` | `sigset_t`, `sigaction_t`, `stack_t`, `SIGHUP`..`SIGSYS`, `sig_dfl()`/`sig_ign()`/`sig_err()`, `sigaction`, `kill`, `sigprocmask`, `sigwait` |
| `locale.kr` | `<locale.h>` | `lconv`, `LC_*`, `setlocale`, `localeconv` |
| `setjmp.kr` | `<setjmp.h>` | `jmp_buf`, `setjmp`, `longjmp`, `sigsetjmp`, `siglongjmp` |
| `inttypes.kr` | `<inttypes.h>` | `imaxdiv_t`, `imaxabs`, `imaxdiv`, `strtoimax`, `strtoumax` |
| `wchar.kr` | `<wchar.h>` | `wcslen`, `wcscpy`, `wcscmp`, `wmemcpy`, `wmemset`, `btowc`, `wctob` |
| `fenv.kr` | `<fenv.h>` (`#[link("m")]`) | `FE_*`, `fegetround`, `fesetround`, `feclearexcept`, `fetestexcept`, `feraiseexcept` |
| `assert.kr` | `<assert.h>` | `kassert(cond, msg)` |

### `libstd/posix/` (POSIX.1-2017 & Linux glibc)

| Module | Equivalent Header(s) | Key Exports |
| :--- | :--- | :--- |
| `fcntl.kr` | `<fcntl.h>`, `<sys/file.h>` | `flock`, `open`, `openat`, `creat`, `fcntl`, `flock`, `posix_fadvise`, `posix_fallocate`, `O_*`, `F_*`, `AT_*`, `LOCK_*` |
| `unistd.kr` | `<unistd.h>` | `read`/`write`/`pread`/`pwrite`, `pipe`/`pipe2`, `dup`/`dup2`/`dup3`, `fork`/`vfork`/`exec*`, `getcwd`, `getpid`/`getuid`/`getgid`, `sysconf`, `getopt`, `environ` |
| `stat.kr` | `<sys/stat.h>`, `<sys/statvfs.h>` | `stat_t`, `statvfs_t`, `stat`/`fstat`/`lstat`/`fstatat`, `mkdir`, `chmod`, `utimensat`, `statvfs`, `s_isreg()`/`s_isdir()`/`s_islnk()`/... helpers |
| `dirent.kr` | `<dirent.h>` | `DIR`, `dirent`, `opendir`, `fdopendir`, `readdir`, `closedir`, `scandir`, `alphasort`, `DT_*` |
| `mmap.kr` | `<sys/mman.h>` | `mmap`, `munmap`, `mprotect`, `msync`, `madvise`, `mlock`, `shm_open`, `shm_unlink`, `PROT_*`, `MAP_*`, `map_failed()` |
| `uio.kr` | `<sys/uio.h>` | `iovec`, `readv`, `writev`, `preadv`, `pwritev` |
| `poll.kr` | `<poll.h>`, `<sys/select.h>`, `<sys/epoll.h>` | `pollfd`, `fd_set`, `epoll_event` (`#[packed]`), `poll`, `ppoll`, `select`, `pselect`, `epoll_*`, `fd_zero`/`fd_add`/`fd_clr`/`fd_isset` |
| `ioctl.kr` | `<sys/ioctl.h>` | `ioctl`, `TIOCGWINSZ`, `TIOCSWINSZ`, `FIONREAD`, `FIONBIO` |
| `wait.kr` | `<sys/wait.h>` | `wait`, `waitpid`, `waitid`, `W*`, `w_ifexited()`, `w_exitstatus()`, `w_ifsignaled()`, `w_ifstopped()` |
| `resource.kr` | `<sys/resource.h>` | `rlimit`, `rusage`, `getrlimit`, `setrlimit`, `getrusage`, `getpriority`, `setpriority` |
| `utsname.kr` | `<sys/utsname.h>` | `utsname`, `uname` |
| `socket.kr` | `<sys/socket.h>`, `<sys/un.h>`, `<netinet/in.h>`, `<netinet/tcp.h>`, `<arpa/inet.h>`, `<netdb.h>` | `sockaddr*`, `in_addr`, `in6_addr`, `addrinfo`, `msghdr`, `cmsghdr`, `linger`, `socket`/`socketpair`/`bind`/`listen`/`accept`/`connect`/`send`/`recv`/`getaddrinfo`/`inet_pton`/`htons` |
| `termios.kr` | `<termios.h>` | `termios`, `winsize`, `tcgetattr`, `tcsetattr`, `cfmakeraw`, `TC*`, `V*`, `B*` |
| `pwd_grp.kr` | `<pwd.h>`, `<grp.h>` | `passwd`, `group`, `getpwnam`/`getpwuid`/`getgrnam`/`getgrgid` (and `_r` variants) |
| `pthread.kr` | `<pthread.h>`, `<semaphore.h>`, `<sched.h>` (`#[link("pthread")]`) | `pthread_*` (thread, attr, mutex, cond, rwlock, barrier, spinlock, once, key), `sem_*`, `sched_*` |
| `dlfcn.kr` | `<dlfcn.h>` (`#[link("dl")]`) | `Dl_info`, `dlopen`, `dlsym`, `dlclose`, `dlerror`, `dladdr`, `RTLD_*` |
| `regex.kr` | `<regex.h>` | `regex_t`, `regmatch_t`, `regcomp`, `regexec`, `regerror`, `regfree`, `REG_*` |
| `glob.kr` | `<glob.h>` | `glob_t`, `glob`, `globfree`, `GLOB_*` |
| `spawn.kr` | `<spawn.h>` | `posix_spawn`, `posix_spawnp`, `posix_spawn_file_actions_*`, `posix_spawnattr_*` |
| `ipc.kr` | `<sys/ipc.h>`, `<sys/shm.h>` | `ftok`, `shmget`, `shmat`, `shmdt`, `shmctl`, `IPC_*` |
| `linux.kr` | `<sys/eventfd.h>`, `<sys/timerfd.h>`, `<sys/signalfd.h>`, `<sys/sendfile.h>`, `<sys/random.h>` | `eventfd`, `timerfd_*`, `signalfd`, `sendfile`, `getrandom`, `syscall` |

### `libstd/SDL3/sdl3.kr` (Basic SDL3 Binding)

- Kept separate from `std.kr`; links `libSDL3` automatically via `#[link("SDL3")]`.
- ABI verified against **SDL 3.4.22** on Linux x86_64:
  - Init, version, hints, errors (`SDL_Init`, `SDL_Quit`, `SDL_GetVersion`, `SDL_GetError`, `SDL_SetHint`)
  - Window & Renderer (`SDL_CreateWindowAndRenderer`, `SDL_SetRenderVSync`, `SDL_SetRenderLogicalPresentation`, `SDL_SetRenderDrawColor`, `SDL_SetRenderDrawBlendMode`, `SDL_RenderClear`, `SDL_RenderPoint`, `SDL_RenderLine`, `SDL_RenderRect`, `SDL_RenderFillRect`, `SDL_RenderDebugText`, `SDL_RenderDebugTextFormat`, `SDL_RenderPresent`)
  - Textures (`SDL_CreateTexture`, `SDL_UpdateTexture`, `SDL_RenderTexture`, `SDL_DestroyTexture`)
  - Events & Input (`SDL_Event` union: `sizeof = 128`, `align = 8`, field `ev_type` because `type` is a Krust keyword; `SDL_WindowEvent`, `SDL_KeyboardEvent`, `SDL_MouseMotionEvent`, `SDL_MouseButtonEvent`, `SDL_PollEvent`, `SDL_WaitEvent`, `SDL_GetKeyboardState`, `SDL_GetMouseState`)
  - Timer (`SDL_GetTicks`, `SDL_GetTicksNS`, `SDL_Delay`)

## C Porting Notes

- C preprocessor macros (`errno`, `S_ISDIR`, `WEXITSTATUS`, `FD_ZERO`/`FD_SET`, `SIG_DFL`/`SIG_IGN`, `MAP_FAILED`, `isnan`/`isinf`/`isfinite`, `assert`) are provided as normal Krust helper functions.
- Compiler/preprocessor-only or C11 atomic/complex headers (`<stdatomic.h>`, `<stdalign.h>`, `<stdarg.h>`, `<stdbool.h>`, `<tgmath.h>`, `<complex.h>`) are not bound as FFI headers because the compiler provides those features natively (e.g., `va_list`/`va_start`/`va_arg`, `bool`, `alignof`).
- The structs corresponding to `struct stat`, `struct statvfs`, and `struct sigaction` are named `stat_t`, `statvfs_t`, and `sigaction_t` to avoid colliding with the identically named functions in Krust's flat C-style namespace.
- `libstd/SDL3/sdl3.kr` retains `_opaque` struct placeholders and `ev_type` for backward compatibility, although `krustc` now supports opaque declarations (`struct SDL_Window;`), anonymous nested unions, and raw identifiers (`r#type`).
- Layouts currently target **Linux x86_64 glibc (LP64)**. Supporting musl, Darwin, or AAPCS64 requires separate target-specific layout definitions.
