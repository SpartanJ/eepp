/*
   The latest version of this library is available on GitHub;
   https://github.com/sheredom/subprocess.h
*/

/*
   This is free and unencumbered software released into the public domain.

   Anyone is free to copy, modify, publish, use, compile, sell, or
   distribute this software, either in source code form or as a compiled
   binary, for any purpose, commercial or non-commercial, and by any
   means.

   In jurisdictions that recognize copyright laws, the author or authors
   of this software dedicate any and all copyright interest in the
   software to the public domain. We make this dedication for the benefit
   of the public at large and to the detriment of our heirs and
   successors. We intend this dedication to be an overt act of
   relinquishment in perpetuity of all present and future rights to this
   software under copyright law.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
   MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
   IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR
   OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
   ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
   OTHER DEALINGS IN THE SOFTWARE.

   For more information, please refer to <http://unlicense.org/>
*/

#ifndef SHEREDOM_SUBPROCESS_H_INCLUDED
#define SHEREDOM_SUBPROCESS_H_INCLUDED

#if defined(_WIN32)
#pragma warning(push, 1)

/* disable warning: '__cplusplus' is not defined as a preprocessor macro,
 * replacing with '0' for '#if/#elif' */
#pragma warning(disable : 4668)
#define _WINBASE_
#endif

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#pragma warning(pop)
#endif

#if defined(_WIN32)
#define subprocess_pure
#define subprocess_weak __inline
#elif defined(__clang__) || defined(__GNUC__)
#define subprocess_pure __attribute__((pure))
#define subprocess_weak __attribute__((weak))
#else
#error Non clang, non gcc, non MSVC compiler found!
#endif

struct subprocess_s;

enum subprocess_option_e {
  // stdout and stderr are the same FILE.
  subprocess_option_combined_stdout_stderr = 0x1,

  // The child process should inherit the environment variables of the parent.
  subprocess_option_inherit_environment = 0x2,

  // Enable asynchronous reading of stdout/stderr before it has completed.
  subprocess_option_enable_async = 0x4,

  // Enable the child process to be spawned with no window visible if supported
  // by the platform.
  subprocess_option_no_window = 0x8,

  // Search for program names in the PATH variable. Always enabled on Windows.
  // Note: this will **not** search for paths in any provided custom environment
  // and instead uses the PATH of the spawning process.
  subprocess_option_search_user_path = 0x10,

  // Inherit the caller's terminal handles; no owned pipes are created.
  subprocess_option_inherit_stdio = 0x40,
  subprocess_option_new_process_group = 0x80,

  // subprocess_terminate also terminates the descendants of the child: it gets
  // its own process group (POSIX) or job object (Windows).
  subprocess_option_kill_tree = 0x100
};

#if defined(__cplusplus)
extern "C" {
#endif

/// @brief Create a process.
/// @param command_line An array of strings for the command line to execute for
/// this process. The last element must be NULL to signify the end of the array.
/// The memory backing this parameter only needs to persist until this function
/// returns.
/// @param options A bit field of subprocess_option_e's to pass.
/// @param out_process The newly created process.
/// @return On success zero is returned.
subprocess_weak int subprocess_create(const char *const command_line[],
                                      int options,
                                      struct subprocess_s *const out_process);

/// @brief Create a process (extended create).
/// @param command_line An array of strings for the command line to execute for
/// this process. The last element must be NULL to signify the end of the array.
/// The memory backing this parameter only needs to persist until this function
/// returns.
/// @param options A bit field of subprocess_option_e's to pass.
/// @param environment An optional array of strings for the environment to use
/// for a child process (each element of the form FOO=BAR). The last element
/// must be NULL to signify the end of the array.
/// @param out_process The newly created process.
/// @return On success zero is returned.
///
/// If `options` contains `subprocess_option_inherit_environment`, then
/// `environment` must be NULL.
subprocess_weak int
subprocess_create_ex(const char *const command_line[], int options,
                     const char *const environment[],
                     const char *working_directory,
                     struct subprocess_s *const out_process);

#if defined(_WIN32)
/// @brief Create a process from native Windows strings.
/// @param command_line A mutable, already quoted UTF-16 command line, as
/// CreateProcessW expects it.
/// @param application An optional UTF-16 path of the executable to run.
/// @param environment An optional UTF-16 environment block (double NUL
/// terminated), or NULL to inherit the parent environment.
/// @param working_directory An optional UTF-16 working directory.
/// @return On success zero is returned.
///
/// eepp supplies native strings so ConPTY, desktop launching and subprocesses
/// share command-line quoting and environment construction.
/// subprocess_create_ex is implemented on top of this function.
subprocess_weak int
subprocess_create_native(wchar_t *command_line, int options,
                         const wchar_t *application, wchar_t *environment,
                         const wchar_t *working_directory,
                         struct subprocess_s *const out_process);
#endif

/// @brief Get the standard input file for a process.
/// @param process The process to query.
/// @return The file for standard input of the process.
///
/// The file returned can be written to by the parent process to feed data to
/// the standard input of the process.
subprocess_pure subprocess_weak FILE *
subprocess_stdin(const struct subprocess_s *const process);

/// @brief Get the standard output file for a process.
/// @param process The process to query.
/// @return The file for standard output of the process.
///
/// The file returned can be read from by the parent process to read data from
/// the standard output of the child process.
subprocess_pure subprocess_weak FILE *
subprocess_stdout(const struct subprocess_s *const process);

/// @brief Get the standard error file for a process.
/// @param process The process to query.
/// @return The file for standard error of the process.
///
/// The file returned can be read from by the parent process to read data from
/// the standard error of the child process.
///
/// If the process was created with the subprocess_option_combined_stdout_stderr
/// option bit set, this function will return NULL, and the subprocess_stdout
/// function should be used for both the standard output and error combined.
subprocess_pure subprocess_weak FILE *
subprocess_stderr(const struct subprocess_s *const process);

/// @brief Wait for a process to finish execution.
/// @param process The process to wait for.
/// @param out_return_code The return code of the returned process (can be
/// NULL).
/// @return On success zero is returned.
///
/// Joining a process will close the stdin pipe to the process.
subprocess_weak int subprocess_join(struct subprocess_s *const process,
                                    int *const out_return_code);

/// @brief Destroy a previously created process.
/// @param process The process to destroy.
/// @return On success zero is returned.
///
/// If the process to be destroyed had not finished execution, it may out live
/// the parent process.
subprocess_weak int subprocess_destroy(struct subprocess_s *const process);

/// @brief Terminate a previously created process.
/// @param process The process to terminate.
/// @return On success zero is returned.
///
/// If the process to be destroyed had not finished execution, it will be
/// terminated (i.e killed).
subprocess_weak int subprocess_terminate(struct subprocess_s *const process);

/// @brief Read the standard output from the child process.
/// @param process The process to read from.
/// @param buffer The buffer to read into.
/// @param size The maximum number of bytes to read.
/// @return The number of bytes actually read into buffer. Can only be 0 if the
/// process has complete.
///
/// The only safe way to read from the standard output of a process during it's
/// execution is to use the `subprocess_option_enable_async` option in
/// conjunction with this method.
subprocess_weak unsigned
subprocess_read_stdout(struct subprocess_s *const process, char *const buffer,
                       unsigned size);

/// @brief Read the standard error from the child process.
/// @param process The process to read from.
/// @param buffer The buffer to read into.
/// @param size The maximum number of bytes to read.
/// @return The number of bytes actually read into buffer. Can only be 0 if the
/// process has complete.
///
/// The only safe way to read from the standard error of a process during it's
/// execution is to use the `subprocess_option_enable_async` option in
/// conjunction with this method.
subprocess_weak unsigned
subprocess_read_stderr(struct subprocess_s *const process, char *const buffer,
                       unsigned size);

subprocess_weak unsigned
subprocess_write_stdin(struct subprocess_s *const process, char *const buffer,
                       unsigned size);

/// @brief Returns if the subprocess is currently still alive and executing.
/// @param process The process to check.
/// @return If the process is still alive non-zero is returned.
subprocess_weak int subprocess_alive(struct subprocess_s *const process);

subprocess_weak void subprocess_init_shutdown(struct subprocess_s *const process);

#if defined(__cplusplus)
#define SUBPROCESS_CAST(type, x) static_cast<type>(x)
#define SUBPROCESS_PTR_CAST(type, x) reinterpret_cast<type>(x)
#define SUBPROCESS_CONST_CAST(type, x) const_cast<type>(x)
#define SUBPROCESS_NULL NULL
#else
#define SUBPROCESS_CAST(type, x) ((type)(x))
#define SUBPROCESS_PTR_CAST(type, x) ((type)(x))
#define SUBPROCESS_CONST_CAST(type, x) ((type)(x))
#define SUBPROCESS_NULL 0
#endif

#if !defined(_WIN32)
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#endif

#if defined(_WIN32)

#if (_MSC_VER < 1920)
#ifdef _WIN64
typedef __int64 subprocess_intptr_t;
typedef unsigned __int64 subprocess_size_t;
#else
typedef int subprocess_intptr_t;
typedef unsigned int subprocess_size_t;
#endif
#else
#include <inttypes.h>

typedef intptr_t subprocess_intptr_t;
typedef size_t subprocess_size_t;
#endif

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreserved-identifier"
#endif

typedef struct _PROCESS_INFORMATION *LPPROCESS_INFORMATION;
typedef struct _SECURITY_ATTRIBUTES *LPSECURITY_ATTRIBUTES;
typedef struct _STARTUPINFOA *LPSTARTUPINFOA;
typedef struct _OVERLAPPED *LPOVERLAPPED;

#ifdef __clang__
#pragma clang diagnostic pop
#endif

#pragma warning(push, 1)
struct subprocess_subprocess_information_s {
  void *hProcess;
  void *hThread;
  unsigned long dwProcessId;
  unsigned long dwThreadId;
};

struct subprocess_security_attributes_s {
  unsigned long nLength;
  void *lpSecurityDescriptor;
  int bInheritHandle;
};

struct subprocess_startup_info_s {
  unsigned long cb;
  wchar_t* lpReserved;
  wchar_t* lpDesktop;
  wchar_t* lpTitle;
  unsigned long dwX;
  unsigned long dwY;
  unsigned long dwXSize;
  unsigned long dwYSize;
  unsigned long dwXCountChars;
  unsigned long dwYCountChars;
  unsigned long dwFillAttribute;
  unsigned long dwFlags;
  unsigned short wShowWindow;
  unsigned short cbReserved2;
  unsigned char *lpReserved2;
  void *hStdInput;
  void *hStdOutput;
  void *hStdError;
};

typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef int BOOL;
typedef wchar_t* LPWSTR;
typedef const wchar_t* LPCWSTR;
typedef unsigned char* LPBYTE;
typedef void* HANDLE;
typedef void* LPVOID;
typedef char CHAR;

#define OFS_MAXPATHNAME 128
typedef struct _OFSTRUCT {
	BYTE cBytes;
	BYTE fFixedDisk;
	WORD nErrCode;
	WORD Reserved1;
	WORD Reserved2;
	CHAR szPathName[OFS_MAXPATHNAME];
} OFSTRUCT, *LPOFSTRUCT, *POFSTRUCT;

typedef struct _STARTUPINFOW {
	DWORD cb;
	LPWSTR lpReserved;
	LPWSTR lpDesktop;
	LPWSTR lpTitle;
	DWORD dwX;
	DWORD dwY;
	DWORD dwXSize;
	DWORD dwYSize;
	DWORD dwXCountChars;
	DWORD dwYCountChars;
	DWORD dwFillAttribute;
	DWORD dwFlags;
	WORD wShowWindow;
	WORD cbReserved2;
	LPBYTE lpReserved2;
	HANDLE hStdInput;
	HANDLE hStdOutput;
	HANDLE hStdError;
} STARTUPINFOW, *LPSTARTUPINFOW;

struct subprocess_overlapped_s {
  uintptr_t Internal;
  uintptr_t InternalHigh;
  union {
    struct {
      unsigned long Offset;
      unsigned long OffsetHigh;
    } DUMMYSTRUCTNAME;
    void *Pointer;
  } DUMMYUNIONNAME;

  void *hEvent;
};

#pragma warning(pop)

__declspec(dllimport) unsigned long __stdcall GetLastError(void);
__declspec(dllimport) int __stdcall SetHandleInformation(void *, unsigned long,
                                                         unsigned long);
__declspec(dllimport) int __stdcall CreatePipe(void **, void **,
                                               LPSECURITY_ATTRIBUTES,
                                               unsigned long);
__declspec(dllimport) void *__stdcall CreateNamedPipeA(
    const char *, unsigned long, unsigned long, unsigned long, unsigned long,
    unsigned long, unsigned long, LPSECURITY_ATTRIBUTES);
__declspec(dllimport) int __stdcall ReadFile(void *, void *, unsigned long,
                                             unsigned long *, LPOVERLAPPED);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, unsigned long,
                                              unsigned long *, LPOVERLAPPED);
__declspec(dllimport) unsigned long __stdcall GetCurrentProcessId(void);
__declspec(dllimport) void *__stdcall GetStdHandle(unsigned long);
__declspec(dllimport) unsigned long __stdcall GetCurrentThreadId(void);
__declspec(dllimport) void *__stdcall CreateFileA(const char *, unsigned long,
                                                  unsigned long,
                                                  LPSECURITY_ATTRIBUTES,
                                                  unsigned long, unsigned long,
                                                  void *);
__declspec(dllimport) void *__stdcall CreateEventA(LPSECURITY_ATTRIBUTES, int,
                                                   int, const char *);
__declspec(dllimport) int __stdcall CreateProcessA(
    const char *, char *, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, int,
    unsigned long, void *, const char *, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
__declspec(dllimport) int __stdcall CloseHandle(void *);
__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(
    void *, unsigned long);
__declspec( dllimport ) int __stdcall CancelIo( void* );
__declspec(dllimport) int __stdcall GetExitCodeProcess(
    void *, unsigned long *lpExitCode);
__declspec(dllimport) int __stdcall TerminateProcess(void *, unsigned int);
__declspec(dllimport) void *__stdcall CreateJobObjectW(LPSECURITY_ATTRIBUTES,
                                                       const wchar_t *);
__declspec(dllimport) int __stdcall AssignProcessToJobObject(void *, void *);
__declspec(dllimport) int __stdcall TerminateJobObject(void *, unsigned int);
__declspec(dllimport) unsigned long __stdcall ResumeThread(void *);
__declspec(dllimport) unsigned long __stdcall WaitForMultipleObjects(
    unsigned long, void *const *, int, unsigned long);
__declspec(dllimport) int __stdcall GetOverlappedResult(void *, LPOVERLAPPED,
                                                        unsigned long *, int);
__declspec(dllimport) int __stdcall FlushFileBuffers(void *);

__declspec(dllimport) int __stdcall CreateProcessW(
	const wchar_t* lpApplicationName, wchar_t* lpCommandLine,
	LPSECURITY_ATTRIBUTES lpProcessAttributes, LPSECURITY_ATTRIBUTES lpThreadAttributes,
	BOOL bInheritHandles,
	DWORD dwCreationFlags,
	LPVOID lpEnvironment,
	const wchar_t* lpCurrentDirectory,
	LPSTARTUPINFOW lpStartupInfo,
	LPPROCESS_INFORMATION lpProcessInformation );

#ifndef CP_UTF8
#define CP_UTF8 65001 // UTF-8 translation
#endif

#ifndef MB_ERR_INVALID_CHARS
#define MB_ERR_INVALID_CHARS 0x00000008 // error for invalid chars
#endif

#ifndef CREATE_UNICODE_ENVIRONMENT
#define CREATE_UNICODE_ENVIRONMENT 0x00000400
#endif

__declspec( dllimport ) int __stdcall MultiByteToWideChar(
	unsigned int CodePage,		// UINT
	unsigned long dwFlags,		// DWORD
	const char* lpMultiByteStr, // LPCCH -> const char*
	int cbMultiByte,
	wchar_t* lpWideCharStr, // LPWSTR -> wchar_t*
	int cchWideChar );

wchar_t* Utf8ToUtf16_C( const char* utf8Str ) {
	if ( utf8Str == NULL ) {
		return NULL;
	}

	int wideCharCount = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		utf8Str,
		-1,
		NULL,
		0
	);

	if ( wideCharCount == 0 ) {
		return NULL;
	}

	wchar_t* wideStr = (wchar_t*)malloc( wideCharCount * sizeof( wchar_t ) );
	if ( wideStr == NULL ) {
		return NULL;
	}

	int result = MultiByteToWideChar( CP_UTF8,
									  MB_ERR_INVALID_CHARS, // Use same flags
									  utf8Str, -1,
									  wideStr,		// Destination buffer
									  wideCharCount // Size of destination buffer in WCHARs
	);

	if ( result == 0 ) {
		free( wideStr );
		return NULL;
	}

	return wideStr;
}

#if defined(_DLL)
#define SUBPROCESS_DLLIMPORT __declspec(dllimport)
#else
#define SUBPROCESS_DLLIMPORT
#endif

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreserved-identifier"
#endif

SUBPROCESS_DLLIMPORT int __cdecl _fileno(FILE *);
SUBPROCESS_DLLIMPORT int __cdecl _open_osfhandle(subprocess_intptr_t, int);
SUBPROCESS_DLLIMPORT subprocess_intptr_t __cdecl _get_osfhandle(int);

#ifdef _MSC_VER
void *__cdecl _alloca(subprocess_size_t);
#else
#include <malloc.h>
#endif

#ifdef __clang__
#pragma clang diagnostic pop
#endif

#else
typedef size_t subprocess_size_t;
#endif

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpadded"
#endif
struct subprocess_s {
  FILE *stdin_file;
  FILE *stdout_file;
  FILE *stderr_file;

#if defined(_WIN32)
  void *hProcess;
  void *hJob;
  void *hStdInput;
  void *hEventOutput;
  void *hEventInput;
  void *hEventError;
#else
  pid_t child;
  int return_status;
#endif

  subprocess_size_t alive;
  int options;
  int shutting_down;
};
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#if defined(_WIN32)

subprocess_weak int subprocess_create_named_pipe_helper(void **rd, void **wr);
int subprocess_create_named_pipe_helper(void **rd, void **wr) {
  const unsigned long pipeAccessInbound = 0x00000001;
  const unsigned long pipeAccessOutbound = 0x00000002;
  const unsigned long fileFlagOverlapped = 0x40000000;
  const unsigned long pipeTypeByte = 0x00000000;
  const unsigned long pipeWait = 0x00000000;
  const unsigned long genericWrite = 0x40000000;
  const unsigned long openExisting = 3;
  const unsigned long fileAttributeNormal = 0x00000080;
  const unsigned long fileNoBuffering = 0x20000000;
  const unsigned long fileWriteThrough = 0x80000000;
  const void *const invalidHandleValue =
      SUBPROCESS_PTR_CAST(void *, ~(SUBPROCESS_CAST(subprocess_intptr_t, 0)));
  struct subprocess_security_attributes_s saAttr = {sizeof(saAttr),
                                                    SUBPROCESS_NULL, 1};
  char name[256] = {0};
  __declspec(thread) static long index = 0;
  const long unique = index++;

#if _MSC_VER < 1900
#pragma warning(push, 1)
#pragma warning(disable : 4996)
  _snprintf(name, sizeof(name) - 1,
            "\\\\.\\pipe\\sheredom_subprocess_h.%08lx.%08lx.%ld",
            GetCurrentProcessId(), GetCurrentThreadId(), unique);
#pragma warning(pop)
#else
  snprintf(name, sizeof(name) - 1,
           "\\\\.\\pipe\\sheredom_subprocess_h.%08lx.%08lx.%ld",
           GetCurrentProcessId(), GetCurrentThreadId(), unique);
#endif

  *rd =
      CreateNamedPipeA(name, pipeAccessInbound | fileFlagOverlapped,
                       pipeTypeByte | pipeWait, 1, 4096, 4096, SUBPROCESS_NULL,
                       SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr));

  if (invalidHandleValue == *rd) {
    return -1;
  }

  *wr = CreateFileA(name, genericWrite, SUBPROCESS_NULL,
                    SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), openExisting,
                    fileAttributeNormal | fileNoBuffering | fileWriteThrough, SUBPROCESS_NULL );

  if (invalidHandleValue == *wr) {
    return -1;
  }

  return 0;
}
#endif

int subprocess_create(const char *const commandLine[], int options,
                      struct subprocess_s *const out_process) {
  return subprocess_create_ex(commandLine, options, SUBPROCESS_NULL,
                              SUBPROCESS_NULL, out_process);
}

#if !defined(_WIN32)
subprocess_weak
void subprocess_set_async(struct subprocess_s *const out_process) {
    if (out_process->options & subprocess_option_enable_async) {
      int stdin_fd = fileno( out_process->stdin_file );
      fcntl( stdin_fd, F_SETFL, fcntl( stdin_fd, F_GETFL ) | O_NONBLOCK );
      int stdout_fd = fileno( out_process->stdout_file );
      fcntl( stdout_fd, F_SETFL, fcntl( stdout_fd, F_GETFL ) | O_NONBLOCK );
      if (!(out_process->options & subprocess_option_combined_stdout_stderr)) {
        int stderr_fd = fileno( out_process->stderr_file );
        fcntl( stderr_fd, F_SETFL, fcntl( stderr_fd, F_GETFL ) | O_NONBLOCK );
      }
    }
}
#endif

#if defined(_WIN32)
int subprocess_create_native(wchar_t *commandLine, int options,
                             const wchar_t *application, wchar_t *environment,
                             const wchar_t *working_directory,
                             struct subprocess_s *const out_process) {
  if ((options & subprocess_option_inherit_stdio) &&
      (options & (subprocess_option_enable_async |
                  subprocess_option_combined_stdout_stderr))) {
    return -1;
  }
  out_process->stdin_file = SUBPROCESS_NULL;
  out_process->stdout_file = SUBPROCESS_NULL;
  out_process->stderr_file = SUBPROCESS_NULL;
  int fd;
  void *rd, *wr;
  unsigned long flags = CREATE_UNICODE_ENVIRONMENT;
  const unsigned long startFUseStdHandles = 0x00000100;
  const unsigned long handleFlagInherit = 0x00000001;
  const unsigned long createNoWindow = 0x08000000;
  struct subprocess_subprocess_information_s processInfo;
  struct subprocess_security_attributes_s saAttr = {sizeof(saAttr),
                                                    SUBPROCESS_NULL, 1};
  STARTUPINFOW startInfo = { 0,
                                                SUBPROCESS_NULL,
                                                SUBPROCESS_NULL,
                                                SUBPROCESS_NULL,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                0,
                                                SUBPROCESS_NULL,
                                                SUBPROCESS_NULL,
                                                SUBPROCESS_NULL,
                                                SUBPROCESS_NULL};

  startInfo.cb = sizeof(startInfo);
  startInfo.dwFlags = startFUseStdHandles;
  if (options & subprocess_option_new_process_group) {
    flags |= 0x00000200; /* CREATE_NEW_PROCESS_GROUP */
  }

  if (!(options & subprocess_option_inherit_stdio) &&
      subprocess_option_no_window == (options & subprocess_option_no_window)) {
    flags |= createNoWindow;
  }

  if (options & subprocess_option_inherit_stdio) {
    startInfo.hStdInput = GetStdHandle(SUBPROCESS_CAST(unsigned long, -10));
    startInfo.hStdOutput = GetStdHandle(SUBPROCESS_CAST(unsigned long, -11));
    startInfo.hStdError = GetStdHandle(SUBPROCESS_CAST(unsigned long, -12));
  } else {
    if (!CreatePipe(&rd, &wr,
                    SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), 0)) {
      return -1;
    }

    if (!SetHandleInformation(wr, handleFlagInherit, 0)) {
      return -1;
    }

    fd = _open_osfhandle(SUBPROCESS_PTR_CAST(subprocess_intptr_t, wr), 0);

    if (-1 != fd) {
      out_process->stdin_file = _fdopen(fd, "wb");

      if (SUBPROCESS_NULL == out_process->stdin_file) {
        return -1;
      }
    }

    startInfo.hStdInput = rd;

    if (options & subprocess_option_enable_async) {
      if (subprocess_create_named_pipe_helper(&rd, &wr)) {
        return -1;
      }
    } else {
      if (!CreatePipe(&rd, &wr,
                      SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), 0)) {
        return -1;
      }
    }

    if (!SetHandleInformation(rd, handleFlagInherit, 0)) {
      return -1;
    }

    fd = _open_osfhandle(SUBPROCESS_PTR_CAST(subprocess_intptr_t, rd), 0);

    if (-1 != fd) {
      out_process->stdout_file = _fdopen(fd, "rb");

      if (SUBPROCESS_NULL == out_process->stdout_file) {
        return -1;
      }
    }

    startInfo.hStdOutput = wr;

    if (subprocess_option_combined_stdout_stderr ==
        (options & subprocess_option_combined_stdout_stderr)) {
      out_process->stderr_file = out_process->stdout_file;
      startInfo.hStdError = startInfo.hStdOutput;
    } else {
      if (options & subprocess_option_enable_async) {
        if (subprocess_create_named_pipe_helper(&rd, &wr)) {
          return -1;
        }
      } else {
        if (!CreatePipe(&rd, &wr,
                        SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr),
                        0)) {
          return -1;
        }
      }

      if (!SetHandleInformation(rd, handleFlagInherit, 0)) {
        return -1;
      }

      fd = _open_osfhandle(SUBPROCESS_PTR_CAST(subprocess_intptr_t, rd), 0);

      if (-1 != fd) {
        out_process->stderr_file = _fdopen(fd, "rb");

        if (SUBPROCESS_NULL == out_process->stderr_file) {
          return -1;
        }
      }

      startInfo.hStdError = wr;
    }
  }

  if (options & subprocess_option_enable_async) {
    out_process->hEventInput =
        CreateEventA(SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), 1, 1,
                     SUBPROCESS_NULL);
    out_process->hEventOutput =
        CreateEventA(SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), 1, 1,
                     SUBPROCESS_NULL);
    out_process->hEventError =
        CreateEventA(SUBPROCESS_PTR_CAST(LPSECURITY_ATTRIBUTES, &saAttr), 1, 1,
                     SUBPROCESS_NULL);
  } else {
    out_process->hEventInput = SUBPROCESS_NULL;
    out_process->hEventOutput = SUBPROCESS_NULL;
    out_process->hEventError = SUBPROCESS_NULL;
  }

  out_process->hJob = SUBPROCESS_NULL;
  if (options & subprocess_option_kill_tree) {
    // Suspended until it is in the job, so that it cannot start a process outside it.
    const unsigned long createSuspended = 0x00000004;
    flags |= createSuspended;
  }

  if (!CreateProcessW(
          application, commandLine, SUBPROCESS_NULL, SUBPROCESS_NULL, 1,
          flags, environment, working_directory, &startInfo,
          SUBPROCESS_PTR_CAST(LPPROCESS_INFORMATION, &processInfo))) {
    // The child ends of these pipes have not been transferred to a child.
    if (!(options & subprocess_option_inherit_stdio)) {
      CloseHandle(startInfo.hStdInput);
      CloseHandle(startInfo.hStdOutput);
      if (startInfo.hStdError != startInfo.hStdOutput)
        CloseHandle(startInfo.hStdError);
    }
    return -1;
  }

  out_process->hProcess = processInfo.hProcess;

  out_process->hStdInput = (options & subprocess_option_inherit_stdio)
                               ? SUBPROCESS_NULL
                               : startInfo.hStdInput;

  if (options & subprocess_option_kill_tree) {
    out_process->hJob = CreateJobObjectW(SUBPROCESS_NULL, SUBPROCESS_NULL);
    if (out_process->hJob &&
        !AssignProcessToJobObject(out_process->hJob, processInfo.hProcess)) {
      // Only the child can be terminated then.
      CloseHandle(out_process->hJob);
      out_process->hJob = SUBPROCESS_NULL;
    }
    ResumeThread(processInfo.hThread);
  }

  // We don't need the handle of the primary thread in the called process.
  CloseHandle(processInfo.hThread);

  if (!(options & subprocess_option_inherit_stdio) &&
      SUBPROCESS_NULL != startInfo.hStdOutput) {
    CloseHandle(startInfo.hStdOutput);

    if (startInfo.hStdError != startInfo.hStdOutput) {
      CloseHandle(startInfo.hStdError);
    }
  }

  out_process->alive = 1;

  out_process->options = options;

  return 0;
}
#endif

#if !defined(_WIN32)
/* Children only get the ends mapped to their standard streams: with a copy of any other end,
   closing a stream would not be seen on its other side. */
subprocess_weak int subprocess_pipe(int fds[2]);
int subprocess_pipe(int fds[2]) {
  int i;
#if defined(__linux__) && defined(_GNU_SOURCE)
  /* Atomic, for the children that other threads create. */
  if (0 != pipe2(fds, O_CLOEXEC)) {
    return -1;
  }
#else
  if (0 != pipe(fds)) {
    return -1;
  }
#endif
  for (i = 0; i < 2; i++) {
    /* Mapping a standard descriptor to itself may keep the flag. */
    fcntl(fds[i], F_SETFD, fds[i] > STDERR_FILENO ? FD_CLOEXEC : 0);
  }
  return 0;
}
#endif

int subprocess_create_ex(const char *const commandLine[], int options,
                         const char *const environment[],
                         const char* working_directory,
                         struct subprocess_s *const out_process) {
#if defined(_WIN32)
  char *commandLineCombined;
  wchar_t *commandLineCombinedW;
  wchar_t *working_directoryW = SUBPROCESS_NULL;
  wchar_t *used_environment = SUBPROCESS_NULL;
  subprocess_size_t len;
  int i, j;
  int need_quoting;
  int result;

  if (subprocess_option_inherit_environment !=
      (options & subprocess_option_inherit_environment)) {
    if (SUBPROCESS_NULL != environment && SUBPROCESS_NULL != environment[0]) {
      size_t total_wchars_for_env = 0;
      wchar_t *current_env_ptr;
      size_t remaining_wchar_capacity;
      for (i = 0; environment[i] != SUBPROCESS_NULL; i++) {
        int wchars_for_str =
            MultiByteToWideChar(CP_UTF8, 0, environment[i], -1, SUBPROCESS_NULL, 0);
        if (wchars_for_str == 0) {
          if (environment[i][0] != '\0')
            return -1;
          wchars_for_str = 1;
        }
        total_wchars_for_env += wchars_for_str;
      }
      total_wchars_for_env += 1;

      used_environment = SUBPROCESS_CAST(
          wchar_t *, malloc(total_wchars_for_env * sizeof(wchar_t)));
      if (!used_environment)
        return -1;

      current_env_ptr = used_environment;
      remaining_wchar_capacity = total_wchars_for_env;
      for (i = 0; environment[i] != SUBPROCESS_NULL; i++) {
        int wchars_written = MultiByteToWideChar(
            CP_UTF8, 0, environment[i], -1, current_env_ptr,
            SUBPROCESS_CAST(int, remaining_wchar_capacity));
        if (wchars_written == 0 ||
            SUBPROCESS_CAST(size_t, wchars_written) >= remaining_wchar_capacity) {
          free(used_environment);
          return -1;
        }
        current_env_ptr += wchars_written;
        remaining_wchar_capacity -= wchars_written;
      }
      *current_env_ptr = L'\0';
    }
  } else if (SUBPROCESS_NULL != environment) {
    return -1;
  }

  // Combine commandLine together into a single string
  len = 0;
  for (i = 0; commandLine[i]; i++) {
    // for the trailing \0
    len++;

    // Quote the argument if it has a space in it
    if (strpbrk(commandLine[i], "\t\v ") != SUBPROCESS_NULL ||
        commandLine[i][0] == '\0')
      len += 2;

    for (j = 0; '\0' != commandLine[i][j]; j++) {
      switch (commandLine[i][j]) {
      default:
        break;
      case '\\':
        if (commandLine[i][j + 1] == '"') {
          len++;
        }

        break;
      case '"':
        len++;
        break;
      }
      len++;
    }
  }

  commandLineCombined = SUBPROCESS_CAST(char *, _alloca(len));

  if (!commandLineCombined) {
    free(used_environment);
    return -1;
  }

  // Gonna re-use len to store the write index into commandLineCombined
  len = 0;

  for (i = 0; commandLine[i]; i++) {
    if (0 != i) {
      commandLineCombined[len++] = ' ';
    }

    need_quoting = strpbrk(commandLine[i], "\t\v ") != SUBPROCESS_NULL ||
                   commandLine[i][0] == '\0';
    if (need_quoting) {
      commandLineCombined[len++] = '"';
    }

    for (j = 0; '\0' != commandLine[i][j]; j++) {
      switch (commandLine[i][j]) {
      default:
        break;
      case '\\':
        if (commandLine[i][j + 1] == '"') {
          commandLineCombined[len++] = '\\';
        }

        break;
      case '"':
        commandLineCombined[len++] = '\\';
        break;
      }

      commandLineCombined[len++] = commandLine[i][j];
    }
    if (need_quoting) {
      commandLineCombined[len++] = '"';
    }
  }

  commandLineCombined[len] = '\0';

  commandLineCombinedW = Utf8ToUtf16_C(commandLineCombined);
  if (working_directory)
    working_directoryW = Utf8ToUtf16_C(working_directory);

  if (!commandLineCombinedW ||
      (working_directory && !working_directoryW)) {
    free(commandLineCombinedW);
    free(working_directoryW);
    free(used_environment);
    return -1;
  }

  result = subprocess_create_native(commandLineCombinedW, options,
                                    SUBPROCESS_NULL, used_environment,
                                    working_directoryW, out_process);

  free(commandLineCombinedW);
  free(used_environment);
  free(working_directoryW);

  return result;
#else
  if ((options & subprocess_option_inherit_stdio) &&
      (options & (subprocess_option_enable_async |
                  subprocess_option_combined_stdout_stderr))) {
    return -1;
  }
  out_process->stdin_file = SUBPROCESS_NULL;
  out_process->stdout_file = SUBPROCESS_NULL;
  out_process->stderr_file = SUBPROCESS_NULL;
  int stdinfd[2];
  int stdoutfd[2];
  int stderrfd[2];
  pid_t child;
  char *const empty_environment[1] = {SUBPROCESS_NULL};

  if (subprocess_option_inherit_environment ==
      (options & subprocess_option_inherit_environment)) {
    if (SUBPROCESS_NULL != environment) {
      return -1;
    }
  }

  if (!(options & subprocess_option_inherit_stdio)) {
    if (0 != subprocess_pipe(stdinfd)) {
      return -1;
    }

    if (0 != subprocess_pipe(stdoutfd)) {
      return -1;
    }

    if (subprocess_option_combined_stdout_stderr !=
        (options & subprocess_option_combined_stdout_stderr)) {
      if (0 != subprocess_pipe(stderrfd)) {
        return -1;
      }
    }
  }

#if defined(SUBPROCESS_USE_POSIX_SPAWN)
  extern char **environ;
  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attributes;
  posix_spawnattr_t *used_attributes = SUBPROCESS_NULL;
  int spawn_result;
  char *const *used_environment;

  if (environment) {
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-qual"
#pragma clang diagnostic ignored "-Wold-style-cast"
#endif
    used_environment = (char *const *)environment;
#ifdef __clang__
#pragma clang diagnostic pop
#endif
  } else if (subprocess_option_inherit_environment ==
             (options & subprocess_option_inherit_environment)) {
    used_environment = environ;
  } else {
    used_environment = empty_environment;
  }

  if (0 != posix_spawn_file_actions_init(&actions)) {
    return -1;
  }

  // Close the stdin write end
  if (!(options & subprocess_option_inherit_stdio) &&
      0 != posix_spawn_file_actions_addclose(&actions, stdinfd[1])) {
    posix_spawn_file_actions_destroy(&actions);
    return -1;
  }

  // Map the read end to stdin
  if (!(options & subprocess_option_inherit_stdio) &&
      0 != posix_spawn_file_actions_adddup2(&actions, stdinfd[0],
                                            STDIN_FILENO)) {
    posix_spawn_file_actions_destroy(&actions);
    return -1;
  }

  // Close the stdout read end
  if (!(options & subprocess_option_inherit_stdio) &&
      0 != posix_spawn_file_actions_addclose(&actions, stdoutfd[0])) {
    posix_spawn_file_actions_destroy(&actions);
    return -1;
  }

  // Map the write end to stdout
  if (!(options & subprocess_option_inherit_stdio) &&
      0 != posix_spawn_file_actions_adddup2(&actions, stdoutfd[1],
                                            STDOUT_FILENO)) {
    posix_spawn_file_actions_destroy(&actions);
    return -1;
  }

  if (subprocess_option_combined_stdout_stderr ==
      (options & subprocess_option_combined_stdout_stderr)) {
    if (!(options & subprocess_option_inherit_stdio) &&
        0 != posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO,
                                              STDERR_FILENO)) {
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
  } else {
    // Close the stderr read end
    if (!(options & subprocess_option_inherit_stdio) &&
        0 != posix_spawn_file_actions_addclose(&actions, stderrfd[0])) {
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
    // Map the write end to stdout
    if (!(options & subprocess_option_inherit_stdio) &&
        0 != posix_spawn_file_actions_adddup2(&actions, stderrfd[1],
                                              STDERR_FILENO)) {
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
  }

#if !TARGET_OS_IPHONE
  if (working_directory) {
#if defined(__APPLE__) && defined(__MAC_OS_X_VERSION_MIN_REQUIRED__) && \
    __MAC_OS_X_VERSION_MIN_REQUIRED__ >= 110000
    if (0 != posix_spawn_file_actions_addchdir(&actions, working_directory)) {
#else
    if (0 != posix_spawn_file_actions_addchdir_np(&actions, working_directory)) {
#endif
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
  }
#endif

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-qual"
#pragma clang diagnostic ignored "-Wold-style-cast"
#endif
  if (options & subprocess_option_kill_tree) {
    if (0 != posix_spawnattr_init(&attributes)) {
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
    used_attributes = &attributes;
    // A process group id of 0 makes the child the leader of a new group.
    if (0 != posix_spawnattr_setpgroup(&attributes, 0) ||
        0 != posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP)) {
      posix_spawnattr_destroy(&attributes);
      posix_spawn_file_actions_destroy(&actions);
      return -1;
    }
  }

  if (subprocess_option_search_user_path ==
      (options & subprocess_option_search_user_path)) {
    spawn_result = posix_spawnp(&child, commandLine[0], &actions, used_attributes,
                                (char *const *)commandLine, used_environment);
  } else {
    spawn_result = posix_spawn(&child, commandLine[0], &actions, used_attributes,
                               (char *const *)commandLine, used_environment);
  }
  if (used_attributes) {
    posix_spawnattr_destroy(used_attributes);
  }
  if (0 != spawn_result) {
    posix_spawn_file_actions_destroy(&actions);
    return -1;
  }
#ifdef __clang__
#pragma clang diagnostic pop
#endif

  if (!(options & subprocess_option_inherit_stdio)) {
    // Close the stdin read end
    close(stdinfd[0]);
    // Store the stdin write end
    out_process->stdin_file = fdopen(stdinfd[1], "wb");

    // Close the stdout write end
    close(stdoutfd[1]);
    // Store the stdout read end
    out_process->stdout_file = fdopen(stdoutfd[0], "rb");

    if (subprocess_option_combined_stdout_stderr ==
        (options & subprocess_option_combined_stdout_stderr)) {
      out_process->stderr_file = out_process->stdout_file;
    } else {
      // Close the stderr write end
      close(stderrfd[1]);
      // Store the stderr read end
      out_process->stderr_file = fdopen(stderrfd[0], "rb");
    }
  }

  // Store the child's pid
  out_process->child = child;

  out_process->alive = 1;

  out_process->options = options;

  posix_spawn_file_actions_destroy(&actions);

  subprocess_set_async(out_process);

  return 0;
#else
  child = fork();

  if (-1 == child) {
    return -1;
  }

  if (options & subprocess_option_kill_tree) {
    // Set by both sides: neither can rely on the other having run first.
    setpgid(child, child);
  }

  if (0 == child) {
    if (!(options & subprocess_option_inherit_stdio)) {
      // Close the stdin write end
      close(stdinfd[1]);
      // Map the read end to stdin
      dup2(stdinfd[0], STDIN_FILENO);

      // Close the stdout read end
      close(stdoutfd[0]);
      // Map the write end to stdout
      dup2(stdoutfd[1], STDOUT_FILENO);

      if (subprocess_option_combined_stdout_stderr ==
          (options & subprocess_option_combined_stdout_stderr)) {
        dup2(STDOUT_FILENO, STDERR_FILENO);
      } else {
        // Close the stderr read end
        close(stderrfd[0]);
        // Map the write end to stdout
        dup2(stderrfd[1], STDERR_FILENO);
      }
    }

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-qual"
#pragma clang diagnostic ignored "-Wold-style-cast"
#endif
    if (working_directory)
      chdir(working_directory);

    if (environment) {
      _Exit(execve(commandLine[0], (char *const *)commandLine,
                   (char *const *)environment));
    } else if (subprocess_option_inherit_environment !=
               (options & subprocess_option_inherit_environment)) {
      _Exit(execve(commandLine[0], (char *const *)commandLine,
                   empty_environment));
    } else {
      _Exit(execvp(commandLine[0], (char *const *)commandLine));
    }

#ifdef __clang__
#pragma clang diagnostic pop
#endif
  } else {
    if (!(options & subprocess_option_inherit_stdio)) {
      // Close the stdin read end
      close(stdinfd[0]);
      // Store the stdin write end
      out_process->stdin_file = fdopen(stdinfd[1], "wb");

      // Close the stdout write end
      close(stdoutfd[1]);
      // Store the stdout read end
      out_process->stdout_file = fdopen(stdoutfd[0], "rb");

      if (subprocess_option_combined_stdout_stderr ==
          (options & subprocess_option_combined_stdout_stderr)) {
        out_process->stderr_file = out_process->stdout_file;
      } else {
        // Close the stderr write end
        close(stderrfd[1]);
        // Store the stderr read end
        out_process->stderr_file = fdopen(stderrfd[0], "rb");
      }
    }

    // Store the child's pid
    out_process->child = child;

    out_process->alive = 1;

    out_process->options = options;

    subprocess_set_async(out_process);

    return 0;
  }
#endif

#endif
}

FILE *subprocess_stdin(const struct subprocess_s *const process) {
  return process->stdin_file;
}

FILE *subprocess_stdout(const struct subprocess_s *const process) {
  return process->stdout_file;
}

FILE *subprocess_stderr(const struct subprocess_s *const process) {
  if (process->stdout_file != process->stderr_file) {
    return process->stderr_file;
  } else {
    return SUBPROCESS_NULL;
  }
}

int subprocess_join(struct subprocess_s *const process,
                    int *const out_return_code) {
#if defined(_WIN32)
  const unsigned long infinite = 0xFFFFFFFF;

  if (process->stdin_file) {
    fclose(process->stdin_file);
    process->stdin_file = SUBPROCESS_NULL;
  }

  if (process->hStdInput) {
    CloseHandle(process->hStdInput);
    process->hStdInput = SUBPROCESS_NULL;
  }

  if (process->hProcess) {
    WaitForSingleObject( process->hProcess, infinite );
  }

  if (out_return_code) {
    if (process->hProcess && !GetExitCodeProcess(process->hProcess,
        SUBPROCESS_PTR_CAST(unsigned long *, out_return_code))) {
      return -1;
    }
  }

  process->alive = 0;

  return 0;
#else
  int status = 0;

  if (process->stdin_file) {
    fclose(process->stdin_file);
    process->stdin_file = SUBPROCESS_NULL;
  }

  if (process->child) {
    if (process->child != waitpid(process->child, &status, 0)) {
      return -1;
    }

    process->child = 0;

    if (WIFEXITED(status)) {
      process->return_status = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
      process->return_status = 128 + WTERMSIG(status);
    } else {
      process->return_status = EXIT_FAILURE;
    }

    process->alive = 0;
  }

  if (out_return_code) {
    *out_return_code = process->return_status;
  }

  return 0;
#endif
}

int subprocess_destroy(struct subprocess_s *const process) {
  if (process->stdin_file) {
    fclose(process->stdin_file);
    process->stdin_file = SUBPROCESS_NULL;
  }

  if ( process->stdout_file ) {
#if defined(_WIN32)
	  if ( process->options & subprocess_option_enable_async ) {
		  /* Get the underlying OS handle from the FILE stream */
		  int fd = _fileno( process->stdout_file );
		  void* handle = SUBPROCESS_PTR_CAST( void*, _get_osfhandle( fd ) );

		  if ( handle != (void*)-1 ) {
			  CancelIo( handle );
		  }
	  }
#endif
    fclose(process->stdout_file);

    if (process->stdout_file != process->stderr_file) {
#if defined(_WIN32)
		if ( process->options & subprocess_option_enable_async ) {
			int fd = _fileno( process->stderr_file );
			void* handle = SUBPROCESS_PTR_CAST( void*, _get_osfhandle( fd ) );

			if ( handle != (void*)-1 ) {
				CancelIo( handle );
			}
		}
#endif
      fclose(process->stderr_file);
    }

    process->stdout_file = SUBPROCESS_NULL;
    process->stderr_file = SUBPROCESS_NULL;
  }

#if defined(_WIN32)
  if (process->hJob) {
    CloseHandle(process->hJob);
    process->hJob = SUBPROCESS_NULL;
  }

  if (process->hProcess) {
    CloseHandle(process->hProcess);
    process->hProcess = SUBPROCESS_NULL;

    if (process->hStdInput) {
      CloseHandle(process->hStdInput);
      process->hStdInput = SUBPROCESS_NULL;
    }
  }

  if (process->hEventInput) {
    CloseHandle(process->hEventInput);
    process->hEventInput = SUBPROCESS_NULL;
  }

  if (process->hEventOutput) {
    CloseHandle(process->hEventOutput);
    process->hEventOutput = SUBPROCESS_NULL;
  }

  if (process->hEventError) {
    CloseHandle(process->hEventError);
    process->hEventError = SUBPROCESS_NULL;
  }
#endif

  return 0;
}

int subprocess_terminate(struct subprocess_s *const process) {
#if defined(_WIN32)
  unsigned int killed_process_exit_code;
  int success_terminate;
  int windows_call_result;

  killed_process_exit_code = 99;
  windows_call_result =
      process->hJob
          ? TerminateJobObject(process->hJob, killed_process_exit_code)
          : TerminateProcess(process->hProcess, killed_process_exit_code);
  success_terminate = (windows_call_result == 0) ? 1 : 0;
  process->alive = 0;
  process->hProcess = NULL;
  return success_terminate;
#else
  int result;
  // The child has not been waited for, so its group id cannot have been reused.
  result = kill((process->options & subprocess_option_kill_tree) ? -process->child
                                                                 : process->child,
                9);
  process->child = 0;
  process->alive = 0;
  return result;
#endif
}

unsigned subprocess_read_stdout(struct subprocess_s *const process,
                                char *const buffer, unsigned size) {
#if defined(_WIN32)
  void *handle;
  unsigned long bytes_read = 0;
  struct subprocess_overlapped_s overlapped = {0, 0, {{0, 0}}, SUBPROCESS_NULL};
  overlapped.hEvent = process->hEventOutput;

  handle = SUBPROCESS_PTR_CAST(void *,
                               _get_osfhandle(_fileno(process->stdout_file)));

  if (!ReadFile(handle, buffer, size, &bytes_read,
                SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped))) {
    const unsigned long errorIoPending = 997;
    unsigned long error = GetLastError();

    // Means we've got an async read!
    if (error == errorIoPending) {
      if (!GetOverlappedResult(handle,
                               SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped),
                               &bytes_read, 1)) {
        const unsigned long errorIoIncomplete = 996;
        const unsigned long errorHandleEOF = 38;
        error = GetLastError();

        if ((error != errorIoIncomplete) && (error != errorHandleEOF)) {
          return 0;
        }
      }
    }
  }

  return SUBPROCESS_CAST(unsigned, bytes_read);
#else
  const int fd = fileno(process->stdout_file);
  const ssize_t bytes_read = read(fd, buffer, size);

  if (bytes_read < 0) {
    return 0;
  }

  return SUBPROCESS_CAST(unsigned, bytes_read);
#endif
}

unsigned subprocess_read_stderr(struct subprocess_s *const process,
                                char *const buffer, unsigned size) {
#if defined(_WIN32)
  void *handle;
  unsigned long bytes_read = 0;
  struct subprocess_overlapped_s overlapped = {0, 0, {{0, 0}}, SUBPROCESS_NULL};
  overlapped.hEvent = process->hEventError;

  handle = SUBPROCESS_PTR_CAST(void *,
                               _get_osfhandle(_fileno(process->stderr_file)));

  if (!ReadFile(handle, buffer, size, &bytes_read,
                SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped))) {
    const unsigned long errorIoPending = 997;
    unsigned long error = GetLastError();

    // Means we've got an async read!
    if (error == errorIoPending) {
      if (!GetOverlappedResult(handle,
                               SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped),
                               &bytes_read, 1)) {
        const unsigned long errorIoIncomplete = 996;
        const unsigned long errorHandleEOF = 38;
        error = GetLastError();

        if ((error != errorIoIncomplete) && (error != errorHandleEOF)) {
          return 0;
        }
      }
    }
  }

  return SUBPROCESS_CAST(unsigned, bytes_read);
#else
  const int fd = fileno(process->stderr_file);
  const ssize_t bytes_read = read(fd, buffer, size);

  if (bytes_read < 0) {
    return 0;
  }

  return SUBPROCESS_CAST(unsigned, bytes_read);
#endif
}

int subprocess_alive(struct subprocess_s *const process) {
  int is_alive = SUBPROCESS_CAST(int, process->alive);

  if (!is_alive) {
    return 0;
  }
#if defined(_WIN32)
  {
    const unsigned long zero = 0x0;
    const unsigned long wait_object_0 = 0x00000000L;

    is_alive = wait_object_0 != WaitForSingleObject(process->hProcess, zero);
  }
#else
  {
    int status = 0;
    pid_t waited;
    do {
      waited = waitpid(process->child, &status, WNOHANG);
    } while (waited < 0 && errno == EINTR);
    is_alive = waited == 0;

    // If the process was successfully waited on we need to cleanup now.
    if (!is_alive) {
      if (waited == process->child && WIFEXITED(status)) {
        process->return_status = WEXITSTATUS(status);
      } else if (waited == process->child && WIFSIGNALED(status)) {
        process->return_status = 128 + WTERMSIG(status);
      } else {
        process->return_status = EXIT_FAILURE;
      }

      // Since we've already successfully waited on the process, we need to wipe
      // the child now.
      process->child = 0;

      if (subprocess_join(process, SUBPROCESS_NULL)) {
        return -1;
      }
    }
  }
#endif

  if (!is_alive) {
    process->alive = 0;
    #if !defined(_WIN32)
    process->child = 0;
    #endif
  }

  return is_alive;
}

subprocess_weak unsigned
subprocess_write_stdin(struct subprocess_s *const process, char *const buffer,
                       unsigned size) {
#if defined(_WIN32)
    void* handle = SUBPROCESS_PTR_CAST(void *,
                   _get_osfhandle(_fileno(process->stdin_file)));
    unsigned long bytes_write = 0;
    struct subprocess_overlapped_s overlapped = {0, 0, {{0, 0}}, SUBPROCESS_NULL};
    overlapped.hEvent = process->hEventInput;

    if (!WriteFile(handle, buffer, size, &bytes_write,
                   SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped))) {
       const unsigned long errorIoPending = 997;
       unsigned long error = GetLastError();

       // Means we've got an async write!
       if (error == errorIoPending) {
         if (!GetOverlappedResult(handle,
                                  SUBPROCESS_PTR_CAST(LPOVERLAPPED, &overlapped),
                                  &bytes_write, 1)) {
           const unsigned long errorIoIncomplete = 996;
           const unsigned long errorHandleEOF = 38;
           error = GetLastError();

           if ((error != errorIoIncomplete) && (error != errorHandleEOF)) {
             return 0;
           }
         }
       }
    }
    return SUBPROCESS_CAST(unsigned, bytes_write);
#else
  const int fd = fileno(process->stdin_file);
  int bytes_to_write = size;
  char* buffer_to_write = buffer;
  do {
     const ssize_t ret = write(fd, buffer_to_write, bytes_to_write);

     if (ret > 0) {
        bytes_to_write -= ret;
        buffer_to_write += ret;
        fsync(fd);
     } else if (ret <= 0) {
        if (ret == -1) {
           if (((errno == EAGAIN ) || (errno == EINPROGRESS)) && !process->shutting_down) {
              struct pollfd pfd;
              pfd.fd = fd;
              pfd.events = POLLOUT;
              // Wait up to 1ms, then check shutting_down again
              poll(&pfd, 1, 1);
              continue;
           }
           return -1;
        }
        if (ret == 0)
           return 0;
     }
  } while ( bytes_to_write );
  return bytes_to_write == 0 ? size : -1;
#endif
}

subprocess_weak void subprocess_init_shutdown(struct subprocess_s *const process) {
   process->shutting_down = 1;
}

#if defined(__cplusplus)
} // extern "C"
#endif

#endif /* SHEREDOM_SUBPROCESS_H_INCLUDED */
