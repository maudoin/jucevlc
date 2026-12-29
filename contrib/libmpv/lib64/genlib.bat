
REM buildtoolsbin: use %BUILDTOOLS_BIN% if set, else %VSINSTALLDIR% (VS installation root), else hardcoded BuildTools path.
SETLOCAL
if "%VSINSTALLDIR%"=="" goto :genlib_fallback
SET vsinstalldir=%VSINSTALLDIR%
goto :genlib_done
:genlib_fallback
SET vsinstalldir=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools
:genlib_done
if "%2"=="32" (
  SET machine=x86
  SET buildtoolsbin="%vsinstalldir%\VC\Tools\MSVC\14.38.33130\bin\Hostx86\x86"
) else (
  SET machine=x64
  SET buildtoolsbin="%vsinstalldir%\VC\Tools\MSVC\14.38.33130\bin\Hostx64\x64"
)
if defined BUILDTOOLS_BIN SET buildtoolsbin=%BUILDTOOLS_BIN%
SET dumpbin=%buildtoolsbin%\dumpbin.exe
SET lib=%buildtoolsbin%\lib.exe

REM @echo off

REM Usage: dll2lib input.dll [32|64]
REM
REM Generates some-file.lib from some-file.dll, making an intermediate
REM some-file.def from the results of dumpbin /exports some-file.dll.
REM
REM Requires 'dumpbin' and 'lib' in PATH - run from VS developer prompt.
REM 
REM Script inspired by http://stackoverflow.com/questions/9946322/how-to-generate-an-import-library-lib-file-from-a-dll
SETLOCAL
if "%2"=="32" (SET machine=x86) else (SET machine=x64)
SET batchpath=%~dp0
SET dll_file=%1
SET dll_file_no_ext=%~n1
SET exports_file=%batchpath%/%dll_file_no_ext%-exports.txt
SET def_file=%batchpath%/%dll_file_no_ext%.def
SET lib_file=%batchpath%/%dll_file_no_ext%.lib
SET lib_name=%dll_file_no_ext%
SET dependents_file=%batchpath%/%dll_file_no_ext%-dependents.txt

REM Guard: abort early if dumpbin/lib not found, so a failed run cannot
REM truncate existing .def / -exports.txt / .lib artifacts.
if not exist %dumpbin% (
  echo genlib.bat: dumpbin not found: %dumpbin%
  exit /b 1
)
if not exist %lib% (
  echo genlib.bat: lib.exe not found: %lib%
  exit /b 1
)
if not exist "%dll_file%" (
  echo genlib.bat: input DLL not found: %dll_file%
  exit /b 1
)

REM Write to temporary files first; only overwrite the real artifacts
REM after dumpbin /exports and lib.exe both succeed.
SET exports_tmp=%batchpath%/%dll_file_no_ext%-exports.tmp
SET def_tmp=%batchpath%/%dll_file_no_ext%.tmp.def
SET lib_tmp=%batchpath%/%dll_file_no_ext%.tmp.lib

REM Verify transitive DLL dependencies of the input DLL (kept, not cleaned up).
%dumpbin% /DEPENDENTS %dll_file% > %dependents_file%
if errorlevel 1 (
  echo genlib.bat: dumpbin /DEPENDENTS failed
  exit /b 1
)

%dumpbin% /exports %dll_file% > %exports_tmp%
if errorlevel 1 (
  echo genlib.bat: dumpbin /exports failed
  del %exports_tmp%
  exit /b 1
)

echo LIBRARY %lib_name% > %def_tmp%
echo EXPORTS >> %def_tmp%
for /f "skip=19 tokens=1,4" %%A in (%exports_tmp%) do if NOT "%%B" == "" (echo %%B @%%A >> %def_tmp%)

%lib% /def:%def_tmp% /out:%lib_tmp% /machine:%machine%
if errorlevel 1 (
  echo genlib.bat: lib.exe failed
  del %exports_tmp% %def_tmp% %lib_tmp%
  exit /b 1
)

REM Success: promote temporary files to the real artifacts.
move /Y %exports_tmp% %exports_file%
move /Y %def_tmp% %def_file%
move /Y %lib_tmp% %lib_file%

REM Clean up temporary intermediate files
REM lib.exe generates %dll_file_no_ext%.tmp.exp from the temporary .def
REM (not %dll_file_no_ext%.exp); delete both so no tmp intermediate is left.
del %dll_file_no_ext%.tmp.exp
del %dll_file_no_ext%.exp