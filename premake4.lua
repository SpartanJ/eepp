
function newplatform(plf)
	local name = plf.name
	local description = plf.description

	-- Register new platform
	premake.platforms[name] = {
		cfgsuffix = "_"..name,
		iscrosscompiler = true
	}

	-- Allow use of new platform in --platforms
	table.insert(premake.option.list["platform"].allowed, { name, description })
	table.insert(premake.fields.platforms.allowed, name)

	-- Add compiler support
	premake.gcc.platforms[name] = plf.gcc
end

function newgcctoolchain(toolchain)
	newplatform {
		name = toolchain.name,
		description = toolchain.description,
		gcc = {
			cc = toolchain.prefix .. "gcc",
			cxx = toolchain.prefix .. "g++",
			ar = toolchain.prefix .. "ar",
			cppflags = "-MMD " .. toolchain.cppflags
		}
	}
end

function newclangtoolchain(toolchain)
	newplatform {
		name = toolchain.name,
		description = toolchain.description,
		gcc = {
			cc = toolchain.prefix .. "clang",
			cxx = toolchain.prefix .. "clang++",
			ar = toolchain.prefix .. "ar",
			cppflags = "-MMD " .. toolchain.cppflags
		}
	}
end

newoption { trigger = "mingw-sdk-build-dir", value = "PATH", description = "Use isolated build outputs and SDL dependencies for a MinGW SDK." }
newoption {
	trigger = "mingw-sdk-toolchain",
	value = "VARIANT",
	description = "Select the MinGW SDK toolchain configured by projects/mingw32/make.sh.",
	allowed = {
		{ "gcc-msvcrt", "GCC with MSVCRT" },
		{ "gcc-ucrt64", "GCC with UCRT" },
		{ "llvm-mingw-ucrt", "llvm-mingw with UCRT" },
	}
}

local mingw_sdk_dir = _OPTIONS["mingw-sdk-build-dir"]
local mingw_sdk_toolchain = _OPTIONS["mingw-sdk-toolchain"]
local build_output = mingw_sdk_dir and (path.getabsolute(mingw_sdk_dir) .. "/") or "./"
local dynamic_mingw_runtime = mingw_sdk_toolchain and mingw_sdk_toolchain ~= "gcc-msvcrt"

function is_clang()
	return mingw_sdk_toolchain == "llvm-mingw-ucrt" or _OPTIONS.platform == "clang" or os.is_real("macosx") or os.is_real("ios")
end

newplatform {
	name = "clang",
	description = "Clang",
	gcc = {
		cc = "clang",
		cxx = "clang++",
		ar = "ar",
		cppflags = "-MMD"
	}
}

newplatform {
	name = "clang-static-analyze",
	description = "Clang static analysis build",
	gcc = {
		cc = "clang --analyze",
		cxx = "clang++ --analyze",
		ar = "ar",
		cppflags = "-MMD"
	}
}

newplatform {
	name = "emscripten",
	description = "Emscripten",
	gcc = {
		cc = "emcc",
		cxx = "em++",
		ar = "emar",
		cppflags = "-MMD -D__emscripten__"
	}
}

newgcctoolchain {
	name = "mingw32",
	description = "Mingw32 to cross-compile windows binaries from *nix",
	prefix = "i686-w64-mingw32-",
	cppflags = "-B /usr/bin/i686-w64-mingw32-"
}

newgcctoolchain {
	name = "mingw64",
	description = "Mingw64 to cross-compile windows binaries from *nix",
	prefix = "x86_64-w64-mingw32-",
	cppflags = "-B /usr/bin/x86_64-w64-mingw32-"
}

newgcctoolchain {
	name ="android-arm7",
	description = "Android ARMv7 (not implemented)",
	prefix = iif( os.getenv("ANDROID_NDK"), os.getenv("ANDROID_NDK"), "" ) .. "arm-linux-androideabi-",
	cppflags = "-MMD -arch=armv7 -march=armv7 -marm -mcpu=cortex-a8"
}

toolchain_path = os.getenv("TOOLCHAINPATH")

if not toolchain_path then
	toolchain_path = ""
end

-- cross compiling from linux, totally experimental, using: http://code.google.com/p/ios-toolchain-based-on-clang-for-linux/
newplatform {
	name = "ios-cross-arm7",
	description = "iOS ARMv7 ( cross-compiling )",
	gcc = {
		cc = "ios-clang",
		cxx = "ios-clang++",
		ar = "arm-apple-darwin11-ar",
		cppflags = "-MMD -march=armv7 -marm -mcpu=cortex-a8"
	}
}

newplatform {
	name = "ios-cross-x86",
	description = "iOS x86 ( cross-compiling )",
	gcc = {
		cc = "ios-clang",
		cxx = "ios-clang++",
		ar = "arm-apple-darwin11-ar",
		cppflags = "-MMD -march=i386 -m32"
	}
}

newclangtoolchain {
	name ="ios-arm64",
	description = "iOS ARM64",
	prefix = iif( os.getenv("TOOLCHAINPATH"), os.getenv("TOOLCHAINPATH"), "" ),
	cppflags = "-arch arm64"
}

newclangtoolchain {
	name ="ios-x86",
	description = "iOS x86",
	prefix = iif( os.getenv("TOOLCHAINPATH"), os.getenv("TOOLCHAINPATH"), "" ),
	cppflags = "-m32 -arch i386"
}

newclangtoolchain {
	name ="ios-x86_64",
	description = "iOS x86_64",
	prefix = iif( os.getenv("TOOLCHAINPATH"), os.getenv("TOOLCHAINPATH"), "" ),
	cppflags = "-m64 -arch x86_64"
}

-- FreeBSD builds use clang: default the platform toolchain to clang so the
-- generated makefiles never fall back to gcc and is_clang() reports the truth
-- (LTO and linker flags depend on it). An explicit --platform still wins.
if os.is("bsd") and not _OPTIONS.platform then
	_OPTIONS.platform = "clang"
end

if _OPTIONS.platform then
	-- overwrite the native platform with the options::platform
	premake.gcc.platforms['Native'] = premake.gcc.platforms[_OPTIONS.platform]
end

if mingw_sdk_dir or mingw_sdk_toolchain then
	if not mingw_sdk_dir or not mingw_sdk_toolchain or not os.is("windows") or
	   _ACTION ~= "gmake" or _OPTIONS.platform or _OPTIONS["with-backend"] ~= "SDL3" then
		error("Generate the x86-64 SDL3 SDK with projects/mingw32/make.sh --premake=4")
	end
	local cc, cxx, ar = os.getenv("CC"), os.getenv("CXX"), os.getenv("AR")
	if not cc or not cxx or not ar then
		error("The MinGW SDK requires CC, CXX and AR from the selected toolchain")
	end
	-- The driver is already target-specific. Avoid the legacy mingw64
	-- platform's -B override, which selects host-installed MSVCRT binutils.
	premake.gcc.platforms.Native = { cc = cc, cxx = cxx, ar = ar, cppflags = "-MMD" }
end

newoption { trigger = "with-security-fuzz", description = "Build the standalone NanoSVG libFuzzer target with ASan and UBSan (Clang required)." }
newoption { trigger = "with-openssl", description = "Enables OpenSSL support ( and disables mbedtls backend )." }
newoption { trigger = "with-dynamic-freetype", description = "Dynamic link against freetype." }
newoption { trigger = "with-static-eepp", description = "Force to build the demos and tests with eepp compiled statically" }
newoption { trigger = "with-static-backend", description = "It will try to compile the library with a static backend (only for gcc and mingw).\n\t\t\t\tThe backend should be placed in libs/your_platform/libYourBackend.a" }
newoption { trigger = "with-gles2", description = "Compile with GLES2 support" }
newoption { trigger = "with-gles1", description = "Compile with GLES1 support" }
newoption { trigger = "with-glew", description = "Compile with GLEW support (disabled by default)." }
newoption { trigger = "without-mojoal", description = "Compile without mojoAL as OpenAL implementation (that requires SDL2 backend). Instead it will use openal-soft." }
newoption { trigger = "use-frameworks", description = "In macOS it will try to link the external libraries from its frameworks. For example, instead of linking against SDL2 it will link against SDL2.framework." }
newoption { trigger = "with-mold-linker", description = "Tries to use the mold linker instead of the default linker of the toolchain" }
newoption { trigger = "with-debug-symbols", description = "Release builds are built with debug symbols." }
newoption { trigger = "thread-sanitizer", description ="Compile with ThreadSanitizer." }
newoption { trigger = "address-sanitizer", description = "Compile with AddressSanitizer." }
newoption { trigger = "time-trace", description = "Compile with time trace." }
newoption { trigger = "disable-static-build", description = "Disables eepp static build project, this is just a helper to avoid rebuilding twice eepp while developing the library." }
newoption { trigger = "without-text-shaper", description = "Disables text-shaping capabilities." }
newoption {
	trigger = "font-ascii-metrics",
	description = "Tables used to measure ASCII text faster, for each font size and style. Defaults to full.",
	allowed = {
		{ "none", "No tables" },
		{ "advances", "Only the advances (~0.4 KB each)" },
		{ "full", "Advances and kernings (~9.4 KB each)" },
	}
}
newoption {
	trigger = "with-backend",
	description = "Select the backend to use for window and input handling.\n\t\t\tPremake detects installed backends and defaults to SDL3 when none are found.",
	allowed = {
		{ "SDL2",  "SDL2" },
		{ "SDL3",  "SDL3" },
	}
}
newoption {
    trigger     = "sharedir",
    value       = "PATH",
    description = "Set the shared data directory (default: /usr/share/ecode)",
}
newoption { trigger = "with-static-cpp", description = "Builds statically libstdc++" }
newoption { trigger = "without-globalshortcuts-x11", description = "Builds the Global Shortcuts module without the X11 backend." }
newoption { trigger = "without-globalshortcuts-wayland", description = "Builds Global Shortcuts without the Wayland portal backend." }
newoption { trigger = "without-systray-sni", description = "Builds the System Tray module without the StatusNotifierItem backend." }
newoption { trigger = "without-systray-xembed", description = "Builds the System Tray module without the XEmbed backend." }
newoption { trigger = "without-systemaudio", description = "Do not build the SystemAudio module or eemix." }
newoption { trigger = "without-clipboard", description = "Do not build the Clipboard module or eeclip." }
newoption { trigger = "without-clipboard-probe", description = "Do not build the clipboard probe and integration test programs." }
newoption { trigger = "without-vfs-sftp", description = "Disables sftp:// support in the eepp-vfs module (otherwise the vendored libssh2 is built)." }
newoption { trigger = "with-lto", description = "Enables Link-Time Optimization for release builds." }

function explode(div,str)
	if (div=='') then return false end
	local pos,arr = 0,{}
	for st,sp in function() return string.find(str,div,pos,true) end do
		table.insert(arr,string.sub(str,pos,st-1))
		pos = sp + 1
	end
	table.insert(arr,string.sub(str,pos))
	return arr
end

function os.get_real()
	if 	_OPTIONS.platform == "ios-arm64" or
		_OPTIONS.platform == "ios-x86" or
		_OPTIONS.platform == "ios-x86_64" or
		_OPTIONS.platform == "ios-cross-arm7" or
		_OPTIONS.platform == "ios-cross-x86" then
		return "ios"
	end

	if _OPTIONS.platform == "android-arm7" then
		return "android"
	end

	if _OPTIONS.platform == "mingw32" then
		return _OPTIONS.platform
	end

	if _OPTIONS.platform == "emscripten" then
		return _OPTIONS.platform
	end

	return os.get()
end

function os.is_real( os_name )
	return os.get_real() == os_name
end


-- premake4 has no os.getnumcpus(). Returns 1 whenever the count cannot be read (no nproc or
-- sysctl, as on Haiku, or no io.popen), which selects the single-unit HarfBuzz build.
function num_cpus()
	local count = tonumber( os.getenv( "NUMBER_OF_PROCESSORS" ) or "" )
	if not count and io.popen then
		local ok, handle = pcall( io.popen, "nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null" )
		if ok and handle then
			count = tonumber( handle:read( "*l" ) or "" )
			handle:close()
		end
	end
	return count or 1
end

function glew_supported()
	return not os.is_real("haiku") and not os.is_real("ios") and not os.is_real("android") and not os.is_real("emscripten")
end

function glew_enabled()
	return _OPTIONS["with-glew"] and glew_supported()
end

if os.is_real("haiku") and not os.is64bit() then
	premake.gcc.cc = "gcc-x86"
	premake.gcc.cxx = "g++-x86"
	premake.gcc.ar = "ar-x86"
end

function get_dll_extension()
	if os.is_real("macosx") then
		return "dylib"
	elseif os.is_real("windows") or os.is_real("mingw32") then
		return "dll"
	else
		return "so"
	end
end

function get_host()
	if os.getenv("MSYSTEM") ~= "" and not is_vs() then
		return "msys"
	end
	return os.get()
end

function os_ishost(host)
	return get_host() == host
end

function postsymlinklib(src_path, dst_path, lib)
	if os.is_real("emscripten") then
		return
	end
	if mingw_sdk_dir then
		src_path = build_output .. "libs/windows/x86_64/"
		dst_path = build_output .. dst_path
	else
		dst_path = "../../" .. dst_path
	end
	configuration { "release", "windows" }
		if os_ishost("windows") then
			postbuildcommands { "mklink \"" .. dst_path .. lib .. ".dll\"" .. " \"" .. src_path .. lib .. ".dll\" || ver>nul" }
		else
			postbuildcommands { "ln -sf \"" .. src_path .. lib .. "." .. get_dll_extension() .. "\" \"" .. dst_path .. "\"" }
		end
	configuration { "debug", "windows" }
		if os_ishost("windows") then
			postbuildcommands { "mklink \"" .. dst_path .. lib .. "-debug.dll\"" .. " \"" .. src_path .. lib .. "-debug.dll\" || ver>nul" }
		else
			postbuildcommands { "ln -sf \"" .. src_path .. lib .. "-debug." .. get_dll_extension() .. "\" \"" .. dst_path .. "\"" }
		end
	configuration { "release", "not windows" }
		postbuildcommands { "ln -sf \"" .. src_path .. "lib" .. lib .. "." .. get_dll_extension() .. "\" \"" .. dst_path .. "\"" }
	configuration { "debug", "not windows" }
		postbuildcommands { "ln -sf \"" .. src_path .. "lib" .. lib .. "-debug." .. get_dll_extension() .. "\" \"" .. dst_path .. "\"" }
end

function print_table( table_ref )
	for _, value in pairs( table_ref ) do
		print(value)
	end
end

function table_length(T)
  local count = 0
  for _ in pairs(T) do count = count + 1 end
  return count
end

function args_contains( element )
	return table.contains( _ARGS, element )
end

function multiple_insert( parent_table, insert_table )
	for _, value in pairs( insert_table ) do
		table.insert( parent_table, value )
	end
end

function get_ios_arch()
	local archs = explode( "-", _OPTIONS.platform )
	return archs[ table_length( archs ) ]
end

function os_findlib( name )
	if os.is_real("macosx") and ( is_xcode() or _OPTIONS["use-frameworks"] ) then
		local path = "/Library/Frameworks/" .. name .. ".framework"

		if os.isdir( path ) then
			return path
		end
	end

	return os.findlib( name )
end

function get_backend_link_name( name )
	if os.is_real("macosx") and ( is_xcode() or _OPTIONS["use-frameworks"] ) then
		local fname = name .. ".framework"

		if os_findlib( name ) then -- Search for the framework
			return fname
		end
	end

	return name
end

function string.starts(String,Start)
	if ( _ACTION ) then
		return string.sub(String,1,string.len(Start))==Start
	end

	return false
end

function is_vs()
	return ( string.starts(_ACTION,"vs") )
end

function is_xcode()
	return ( string.starts(_ACTION,"xcode") )
end

-- Release debug symbols only carry functions, line tables and inlining (-g1), which is what
-- backtraces and profilers need: -g also describes every type and local variable, which adds
-- over a third to the GCC compile time. The Symbols flag is still required, since premake strips
-- the binaries without it, and build options are emitted after its -g, so -g1 wins.
function set_release_debug_symbols()
	if _OPTIONS["with-debug-symbols"] then
		flags { "Symbols" }
		if not is_vs() then
			buildoptions { "-g1" }
		end
	end
end

function set_kind()
	if os.is_real("macosx") then
		kind("ConsoleApp")
	else
		kind("WindowedApp")
	end
end

link_list = { }
os_links = { }
backends = { }
static_backends = { }
remote_sdl2_version = "SDL2-2.32.10"
remote_sdl3_version = "SDL3-3.4.22"

local sdk_sdl_version = os.getenv("EEPP_SDK_SDL_VERSION")
local sdk_sdl_dir = mingw_sdk_dir and (build_output .. "dependencies/" ..
	(sdk_sdl_version and ("SDL3-" .. sdk_sdl_version) or remote_sdl3_version) .. "/x86_64-w64-mingw32/")

local function link_windows_icon(name)
	local suffix = (mingw_sdk_dir or os.is64bit()) and ".x64.res" or ".res"
	local file = "bin/assets/icon/" .. name .. suffix
	linkoptions { mingw_sdk_dir and ('"' .. path.getabsolute(file) .. '"') or ("../../" .. file) }
end

function build_arch_configuration()
	if os.is_real("mingw32") or os.is_real("mingw64") then
		buildoptions { "-D__USE_MINGW_ANSI_STDIO=1" }
	end
end

function build_base_configuration( package_name )
	includedirs { "src/thirdparty/zlib" }

	if not os.is("windows") and not os.is_real("emscripten") then
		buildoptions{ "-fPIC" }
	end

	if is_vs() then
		buildoptions { "/utf-8" }
	end

	set_ios_config()
	set_apple_config()
	build_arch_configuration()

	configuration "debug"
		defines { "DEBUG" }
		flags { "Symbols" }
		if not is_vs() then
			buildoptions{ "-Wall", "-std=gnu99" }
		end
		targetname ( package_name .. "-debug" )
		if os.is_real("emscripten") then
			buildoptions{ "-g3" }
		end

	configuration "release"
		defines { "NDEBUG" }
		flags { "OptimizeSpeed" }
		set_release_debug_symbols()
		if not is_vs() then
			buildoptions{ "-Wall", "-std=gnu99" }
		end
		if os.is_real("emscripten") then
			buildoptions{ "-O3" }
		end
		targetname ( package_name )

	configuration "emscripten"
		buildoptions { "-s USE_SDL=2" }
		buildoptions { "-s USE_PTHREADS=1" }
end

function build_base_cpp_configuration( package_name, uses_shared_eepp )
	if not os.is("windows") and not os.is_real("emscripten") then
		buildoptions{ "-fPIC" }
	end

	if not is_vs() then
		buildoptions{ "-std=c++20" }
	else
		buildoptions{ "/std:c++20", "/utf-8", "/Zc:preprocessor" }
	end

	set_ios_config()
	set_apple_config()
	build_arch_configuration()

	if _OPTIONS["with-static-eepp"] and not uses_shared_eepp then
		defines { "EE_STATIC" }
	end

	configuration "debug"
		defines { "DEBUG", "EE_DEBUG", "EE_MEMORY_MANAGER" }
		flags { "Symbols" }
		if not is_vs() then
			buildoptions{ "-Wall" }
		end
		if os.is_real("emscripten") then
			buildoptions{ "-g3" }
		end
		targetname ( package_name .. "-debug" )

	configuration "release"
		defines { "NDEBUG" }
		flags { "OptimizeSpeed" }
		set_release_debug_symbols()
		if not is_vs() then
			buildoptions{ "-Wall" }
		end
		if os.is_real("emscripten") then
			buildoptions{ "-O3" }
		end
		targetname ( package_name )

	configuration "emscripten"
		buildoptions { "-s USE_SDL=2" }
		buildoptions { "-s USE_PTHREADS=1" }
end

-- The legacy MinGW package embeds libstdc++ and winpthread. The UCRT
-- variants use their toolchain's shared C++ runtime.
function add_mingw_runtime()
	if dynamic_mingw_runtime then
		if mingw_sdk_toolchain == "gcc-ucrt64" then
			linkoptions { "-pthread" }
		end
		return
	end
	if not is_vs() and ( os.is_real("mingw32") or os.is_real("mingw64") or os.is_real("windows") ) then
		linkoptions { "-static-libgcc", "-static-libstdc++" }
		linkoptions { "-Wl,-Bstatic", "-lstdc++", "-Wl,--whole-archive", "-lwinpthread", "-Wl,--no-whole-archive", "-Wl,-Bdynamic" }
	end
end

function add_cross_config_links()
	add_mingw_runtime()
	if not is_vs() then
		if os.is_real("ios") then
			linkoptions { "-static-libgcc -static-libstdc++ -Wl,-Bstatic -lstdc++ -lpthread -Wl,-Bdynamic" }
		end
	end
end

function fix_shared_lib_linking_path( package_name, libname )
	if ( "4.4-beta5" == _PREMAKE_VERSION or "HEAD" == _PREMAKE_VERSION ) and not _OPTIONS["with-static-eepp"] and package_name == "eepp" then
		if os.is("macosx") then
			linkoptions { "-install_name @rpath/" .. libname .. ".dylib" }
		elseif os.is("linux") or os.is("bsd") or os.is("haiku") then
			linkoptions { "-Wl,-soname=\"" .. libname .. ".so" .. "\"" }
		end
	end
end

function version_to_number( version )
	versionpart = 0
	versionnum = 0
	versionmod = 1000
	for str in string.gmatch(version, "[^%.]+") do
		versionnum = versionnum + tonumber(str) * versionmod
		versionpart = versionpart + 1
		if versionpart == 1 then
			versionmod = 100
		elseif versionpart == 2 then
			versionmod = 10
		end
	end
	return versionnum
end

function popen( executable_path )
	local handle = io.popen(executable_path)
	local result = handle:read("*a")
	handle:close()
	return result
end

function build_link_configuration( package_name, use_ee_icon, use_sdl_main )
	-- Match the import-library fallback generated by the MinGW build helper.
	if not mingw_sdk_dir then
		configuration "mingw32"
			libdirs { "libs/windows/x86/thirdparty" }
		configuration "mingw64"
			libdirs { "libs/windows/x86_64/thirdparty" }
	end
	configuration {}
	includedirs { "include" }

	local extension = "";

	if package_name ~= "eepp" and package_name ~= "eepp-static" then
		files { "src/eepp/core/memorymanagerglobal.cpp" }
	end

	if package_name == "eepp" then
		defines { "EE_EXPORTS" }
	elseif package_name == "eepp-static" then
		defines { "EE_STATIC" }
	end

	if not is_vs() then
		buildoptions{ "-std=c++20" }
	else
		buildoptions{ "/std:c++20", "/utf-8", "/bigobj", "/Zc:preprocessor" }
	end

	if is_vs() or mingw_sdk_dir then
		configuration "windows"
			if table.contains( backends, "SDL3" ) then
				links { "SDL3" }
				if is_vs() then
					includedirs { "src/thirdparty/" .. remote_sdl3_version .. "/include",
						"src/thirdparty/" .. remote_sdl3_version .. "/include/SDL3" }
				end
				if package_name ~= "eepp" and package_name ~= "eepp-static" and use_sdl_main ~= false then
					-- SDL3 provides main/WinMain through a header instead of SDL2main.lib.
					files { "src/eepp/main/sdl3_main.cpp" }
				end
			end
	end
	configuration {}

	if package_name ~= "eepp" and package_name ~= "eepp-static" then
		if not _OPTIONS["with-static-eepp"] then
			links { "eepp-shared" }
		else
			links { "eepp-static" }
			defines { "EE_STATIC" }
			add_static_links()
			links { link_list }
		end

		if os.is("windows") and not is_vs() then
			if ( true == use_ee_icon ) then
				link_windows_icon("ee")
			end
		end

		if os.is_real("emscripten") then
			extension = ".html"

			if (	package_name ~= "eeew" and
					package_name ~= "eees" and
					package_name ~= "eehttp-request" and
					package_name ~= "eephysics" and
					package_name ~= "eevbo-fbo-batch"
			) then
				if package_name == "ecode" then
					linkoptions { "--preload-file " .. package_name .. "/assets/" }
				else
					linkoptions { "--preload-file assets/" }
				end
			end
		end

		if _OPTIONS.platform == "ios-cross-arm7" then
			extension = ".ios"
		end

		if _OPTIONS.platform == "ios-cross-x86" then
			extension = ".x86.ios"
		end

		if _OPTIONS.platform == "ios-cross-x86_64" then
			extension = ".x86_64.ios"
		end

		if os.is_real("linux") or os.is_real("haiku") or os.is_real("bsd") then
			if _ACTION == "gmake" then
				linkoptions { "-Wl,-rpath,'$$ORIGIN'" }
			elseif _ACTION == "codeblocks" then
				linkoptions { "-Wl,-R\\\\$$$ORIGIN" }
			end
		end
	end

	if ( os.is_real("linux") or os.is_real("bsd") or os.is_real("haiku") ) and
		package_name == "eepp" and _ACTION == "gmake" then
		-- Shared eepp must resolve its own indirect dependencies beside the library.
		linkoptions { "-Wl,-rpath,'$$ORIGIN'" }
	end

	if os.is_real("macosx") then
		-- Resolve bundled dylibs relative to the loading binary and SDL framework builds in
		-- /Library/Frameworks, independently of the working directory. Mach-O uses @loader_path.
		linkoptions { "-Wl,-rpath,@loader_path", "-Wl,-rpath,/Library/Frameworks", "-weak_framework UniformTypeIdentifiers", "-weak_framework UserNotifications" }
	end

	if _OPTIONS["with-mold-linker"] then
		if _OPTIONS.platform == "clang" or _OPTIONS.platform == "clang-analyzer" then
			linkoptions { "-fuse-ld=mold" }
		else
			gccversion = popen( "gcc -dumpfullversion" )
			gccversionnumber = version_to_number( gccversion )
			if gccversionnumber >= 12110 then
				linkoptions { "-fuse-ld=mold" }
			else
				linkoptions { "-B/usr/bin/mold" }
			end
		end
	end

	if not _OPTIONS["without-text-shaper"] then
		defines { "EE_TEXT_SHAPER_ENABLED" }
	end

	if _OPTIONS["with-static-cpp"] and not dynamic_mingw_runtime then
		linkoptions { "-static-libgcc -static-libstdc++" }
	end

	if _OPTIONS["sharedir"] then
	    defines { 'ECODE_SHAREDIR="' .. _OPTIONS["sharedir"] .. '"' }
	end

	set_ios_config()
	set_apple_config()
	build_arch_configuration()

	configuration "debug"
		defines { "DEBUG", "EE_DEBUG", "EE_MEMORY_MANAGER" }
		flags { "Symbols" }

		if not is_vs() and not os.is_real("emscripten") then
			buildoptions{ "-Wall -Wno-long-long" }
		end

		if os.is_real("emscripten") then
			linkoptions{ "--profiling --profiling-funcs -s DEMANGLE_SUPPORT=1 -s NO_DISABLE_EXCEPTION_CATCHING -sALLOW_MEMORY_GROWTH=1" }
			buildoptions { "-s USE_PTHREADS=1" }
			linkoptions { "-s USE_PTHREADS=1 -sPTHREAD_POOL_SIZE=8" }
		end

		fix_shared_lib_linking_path( package_name, "libeepp-debug" )

		if not os.is_real("emscripten") then
			targetname ( package_name .. "-debug" .. extension )
		else
			targetname ( package_name .. extension )
		end

	configuration "release"
		defines { "NDEBUG" }
		flags { "OptimizeSpeed" }
		set_release_debug_symbols()

		if not is_vs() and not os.is_real("emscripten") then
			buildoptions { "-fno-strict-aliasing" }
		end

		fix_shared_lib_linking_path( package_name, "libeepp" )

		targetname ( package_name .. extension )

	configuration "windows"
		add_cross_config_links()

	configuration "emscripten"
		linkoptions { "-s TOTAL_MEMORY=536870912 -s ALLOW_MEMORY_GROWTH=1 -s USE_SDL=2 -s ENVIRONMENT=worker,web -s EXPORTED_RUNTIME_METHODS=ccall" }
		buildoptions { "-s USE_SDL=2" }
		buildoptions { "-s USE_PTHREADS=1" }
		linkoptions { "-s USE_PTHREADS=1 -sPTHREAD_POOL_SIZE=8" }

		if _OPTIONS["with-gles1"] and ( not _OPTIONS["with-gles2"] or _OPTIONS["force-gles1"] ) then
			linkoptions{ "-s LEGACY_GL_EMULATION=1" }
		end

		if _OPTIONS["with-gles2"] and not _OPTIONS["force-gles1"] then
			linkoptions{ "-s FULL_ES2=1" }
		end
end

function generate_os_links()
	if os.is_real("linux") then
		multiple_insert( os_links, { "rt", "pthread", "GL" } )

		if _OPTIONS["without-mojoal"] then
			table.insert( os_links, "openal" )
		end

		if _OPTIONS["with-static-eepp"] then
			table.insert( os_links, "dl" )
		end
	elseif os.is_real("windows") then
		multiple_insert( os_links, { "opengl32", "glu32", "gdi32", "ws2_32", "winmm", "ole32", "oleaut32", "uuid", "shell32", "shlwapi", "dwrite", "uiautomationcore", "comctl32", "advapi32" } )
	elseif os.is_real("mingw32") then
		multiple_insert( os_links, { "opengl32", "glu32", "gdi32", "ws2_32", "winmm", "ole32", "oleaut32", "uuid", "shell32", "shlwapi", "dwrite", "uiautomationcore", "comctl32", "advapi32" } )
	elseif os.is_real("mingw64") then
		multiple_insert( os_links, { "opengl32", "glu32", "gdi32", "ws2_32", "winmm", "ole32", "oleaut32", "uuid", "shell32", "shlwapi", "dwrite", "uiautomationcore", "comctl32", "advapi32" } )
	elseif os.is_real("macosx") then
		multiple_insert( os_links, { "eepp-macos-helper-static", "ApplicationServices.framework", "Cocoa.framework", "OpenGL.framework", "CoreFoundation.framework", "CoreServices.framework", "CoreText.framework" } )
	elseif os.is_real("bsd") then
		multiple_insert( os_links, { "rt", "pthread", "GL" } )
	elseif os.is_real("haiku") then
		multiple_insert( os_links, { "GL", "network", "bsd" } )
	elseif os.is_real("ios") then
		multiple_insert( os_links, { "OpenGLES.framework", "AudioToolbox.framework", "CoreAudio.framework", "Foundation.framework", "CoreFoundation.framework", "CoreText.framework", "UIKit.framework", "QuartzCore.framework", "CoreGraphics.framework", "CoreMotion.framework", "AVFoundation.framework", "GameController.framework" } )
	end

	if _OPTIONS["without-mojoal"] then
		if os.is_real("linux") or os.is_real("bsd") or os.is_real("haiku") or os.is_real("emscripten") then
			multiple_insert( os_links, { "openal" } )
		elseif os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
			if os_ishost("msys") then
				multiple_insert( os_links, { "openal" } )
			else
				multiple_insert( os_links, { "OpenAL32" } )
			end
		elseif os.is_real("macosx") or os.is_real("ios") then
			multiple_insert( os_links, { "OpenAL.framework" } )
		end
	end
end

function parse_args()
	if _OPTIONS["with-gles2"] then
		defines { "EE_GLES2", "SOIL_GLES2" }
	end

	if _OPTIONS["with-gles1"] then
		defines { "EE_GLES1", "SOIL_GLES1" }
	end

	if glew_enabled() then
		defines { "EE_ENABLE_GLEW" }
	end

	if _OPTIONS["thread-sanitizer"] then
		buildoptions { "-fsanitize=thread" }
		linkoptions { "-fsanitize=thread" }
		-- clang links its own sanitizer runtimes, -ltsan is gcc only.
		if not is_clang() then
			links { "tsan" }
		end
	end

	if _OPTIONS["address-sanitizer"] then
		buildoptions { "-fsanitize=address" }
		linkoptions { "-fsanitize=address" }
		-- clang links its own sanitizer runtimes, -lasan is gcc only.
		if not is_clang() then
			links { "asan" }
		end
	end

	if _OPTIONS["time-trace"] then
		buildoptions { "-ftime-trace" }
	end

	if _OPTIONS["with-lto"] and not os.is_real("emscripten") then
		configuration "release"

		if is_vs() then
			buildoptions { "/GL" }
			linkoptions { "/LTCG" }
		elseif is_clang() then
			buildoptions { "-flto=thin" }
			linkoptions { "-flto=thin" }
		else
			buildoptions { "-flto=auto" }
			linkoptions { "-flto=auto" }
		end

		configuration {}
	end
end

local linux_or_bsd = os.is_real("linux") or os.is_real("bsd")

local function eepp_module_dbus_link()
	if linux_or_bsd then
		links { "eepp-dbus-static" }
		if os.is_real("linux") then
			links { "dl" }
		end
	end
end

function add_static_links()
	-- The linking order DOES matter
	-- Expose the symbols that need one static library AFTER adding that static lib

	eepp_module_dbus_link()

	if os.is_real("linux") or os.is_real("bsd") then
		-- Isolate the bundled font and PNG libraries from libdecor's system dependencies.
		-- Static libssh2 consumers use the zlib symbols exported by eepp.
		linkoptions {
			"-Wl,--exclude-libs=libharfbuzz.a:libfreetype.a:liblibpng.a:" ..
			"libharfbuzz-debug.a:libfreetype-debug.a:liblibpng-debug.a"
		}
	end

	-- Add static backends
	if next(static_backends) ~= nil then
		for _, value in pairs( static_backends ) do
			linkoptions { value }
		end
	end

	if not _OPTIONS["with-dynamic-freetype"] then
		links { "freetype-static" }
	end

	if not _OPTIONS["without-text-shaper"] then
		links { "harfbuzz-static", "SheenBidi-static" }
		includedirs { "src/thirdparty/SheenBidi/Headers" }
		defines { "EE_TEXT_SHAPER_ENABLED" }
	end

	if _OPTIONS["font-ascii-metrics"] then
		local levels = { none = 0, advances = 1, full = 2 }
		defines { "EE_FONT_ASCII_METRICS=" .. levels[_OPTIONS["font-ascii-metrics"]] }
	end

	links { "SOIL2-static",
			"simdutf-static",
			"libzip-static",
			"jpeg-compressor-static",
			"zlib-static",
			"imageresampler-static",
			"pugixml-static",
			"vorbis-static",
			"pcre2-8-static",
			"oniguruma-static",
			"libwebp-static",
			"libpng-static",
			"md4c-static",
			"gumbo-parser-static",
			"brotli-static",
	}

	if not _OPTIONS["without-mojoal"] then
		links { "mojoal-static"}
	end

	if not _OPTIONS["with-openssl"] and not os.is_real("emscripten") then
		links { "mbedtls-static" }
	end

	if glew_enabled() then
		links{ "glew-static" }
	end
end

function can_add_static_backend( name )
	if _OPTIONS["with-static-backend"] then
		local path = "libs/" .. os.get_real() .. "/lib" .. name .. ".a"
		return os.isfile(path)
	end
end

function insert_static_backend( name )
	table.insert( static_backends, path.getrelative( "libs/" .. os.get_real(), "./" ) .. "/libs/" .. os.get_real() .. "/lib" .. name .. ".a" )
end

function add_sdl2()
	print("Using SDL2 backend");
	files { "src/eepp/window/backend/SDL2/*.cpp" }
	defines { "EE_BACKEND_SDL_ACTIVE", "EE_SDL_VERSION_2" }

	if not can_add_static_backend("SDL2") then
		if not os.is_real("emscripten") then
			table.insert( link_list, get_backend_link_name( "SDL2" ) )
		end
	else
		insert_static_backend( "SDL2" )
	end
end

function add_sdl3()
	print("Using SDL3 backend");
	files { "src/eepp/window/backend/SDL3/*.cpp" }
	defines { "EE_BACKEND_SDL_ACTIVE", "EE_SDL_VERSION_3" }

	if not can_add_static_backend("SDL3") then
		if not os.is_real("emscripten") then
			table.insert( link_list, get_backend_link_name( "SDL3" ) )
		end
	else
		insert_static_backend( "SDL3" )
	end
end

function set_apple_config()
	if is_xcode() or _OPTIONS["use-frameworks"] then
		linkoptions { "-F /Library/Frameworks" }
		buildoptions { "-F /Library/Frameworks" }
		if table.contains(backends, "SDL2") then
			includedirs { "/Library/Frameworks/SDL2.framework/Headers" }
		end
		if table.contains(backends, "SDL3") then
			includedirs { "/Library/Frameworks/SDL3.framework/Headers" }
		end
	end
	if os.is("macosx") then
		if table.contains(backends, "SDL2") then
			defines { "EE_SDL2_FROM_ROOTPATH" }
		end
		if table.contains(backends, "SDL3") and ( is_xcode() or _OPTIONS["use-frameworks"] ) then
			-- Framework headers are flat; pkg-config exposes the SDL3/ include prefix.
			defines { "EE_SDL3_FROM_ROOTPATH" }
		end
		if not is_xcode() and not _OPTIONS["use-frameworks"] then
			if table.contains(backends, "SDL2") then
				local sdl2flags = popen("sdl2-config --cflags"):gsub("\n", "")
				buildoptions { sdl2flags }
			end
			if table.contains(backends, "SDL3") then
				local sdl3flags = popen("pkg-config --cflags sdl3"):gsub("\n", "")
				buildoptions { sdl3flags }
				local sdl3lib = popen("pkg-config --variable=libdir sdl3"):gsub("\n", "")
				if sdl3lib ~= "" then
					libdirs { sdl3lib }
					linkoptions { '-Wl,-rpath,"' .. sdl3lib .. '"' }
				end
			end
		end
	end
end

function set_ios_config()
	if _OPTIONS.platform == "ios-arm64" or _OPTIONS.platform == "ios-x86" or _OPTIONS.platform == "ios-x86_64" then
		local err = false

		if nil == os.getenv("TOOLCHAINPATH") then
			print("You must set TOOLCHAINPATH environment variable.")
			print("\tExample: /Applications/Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/usr/bin/")
			err = true
		end

		if nil == os.getenv("SYSROOTPATH") then
			print("You must set SYSROOTPATH environment variable.")
			print("\tExample: /Applications/Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS12.1.sdk")
			err = true
		end

		if nil == os.getenv("IOSVERSION") then
			print("You must set IOSVERSION environment variable.")
			print("\tExample: 12.1")
			err = true
		end

		if err then
			os.exit(1)
		end

		local sysroot_path = os.getenv("SYSROOTPATH")
		local framework_path = sysroot_path .. "/System/Library/Frameworks"
		local framework_libs_path = framework_path .. "/usr/lib"
		local sysroot_ver = " -miphoneos-version-min=16.3 -isysroot " .. sysroot_path

		buildoptions { sysroot_ver .. " -I" .. sysroot_path .. "/usr/include" }
		linkoptions { sysroot_ver }
		libdirs { framework_libs_path }
		linkoptions { " -F" .. framework_path .. " -L" .. framework_libs_path .. " -isysroot " .. sysroot_path }
		includedirs { "src/thirdparty/" .. remote_sdl2_version .. "/include" }
	end

	if _OPTIONS.platform == "ios-cross-arm7" or _OPTIONS.platform == "ios-cross-x86" then
		includedirs { "src/thirdparty/" .. remote_sdl2_version .. "/include" }
	end
end

function backend_available( name )
	if os_findlib( name, name ) then
		return true
	end

	-- A custom SDL3 prefix or a cross sysroot may be visible only to pkg-config.
	return name == "SDL3" and
		(os.is_real("linux") or os.is_real("haiku") or
			(os.is_real("macosx") and not is_xcode() and not _OPTIONS["use-frameworks"])) and
		popen("pkg-config --exists sdl3 2>/dev/null && echo yes"):match("yes") ~= nil
end

function select_backend()
	local requested = _OPTIONS["with-backend"]
	if os.is_real("emscripten") then
		return requested or "SDL2"
	end
	if mingw_sdk_dir or os.is_real("mingw32") or os.is_real("mingw64") then
		return requested or "SDL3"
	end

	local preferred = requested or "SDL2"
	if backend_available( preferred ) then
		return preferred
	end
	local alternate = preferred == "SDL2" and "SDL3" or "SDL2"
	if backend_available( alternate ) then
		return alternate
	end

	local fallback = requested or "SDL3"
	print("No installed SDL backend detected. Using " .. fallback .. ".")
	return fallback
end

function check_ssl_support()
	if not os.is_real("emscripten") then
		if _OPTIONS["with-openssl"] then
			if os.is("windows") then
				table.insert( link_list, get_backend_link_name( "libssl" ) )
				table.insert( link_list, get_backend_link_name( "libcrypto" ) )
			else
				table.insert( link_list, get_backend_link_name( "ssl" ) )
				table.insert( link_list, get_backend_link_name( "crypto" ) )
			end

			files { "src/eepp/network/ssl/backend/openssl/*.cpp" }

			defines { "EE_OPENSSL" }
		else
			files { "src/eepp/network/ssl/backend/mbedtls/*.cpp" }

			defines { "EE_MBEDTLS" }
		end

		defines { "EE_SSL_SUPPORT" }
	end
end

function set_macos_and_ios_config()
	if os.is_real("macosx") and ( is_xcode() or _OPTIONS["use-frameworks"] ) then
		libdirs { "/System/Library/Frameworks", "/Library/Frameworks" }
	elseif os.is_real("macosx") then
		libdirs { "/opt/homebrew/lib" }
	end

	libdirs { "src/thirdparty" }

	if _OPTIONS["use-frameworks"] then
		defines { "EE_USE_FRAMEWORKS" }
	end
end

function eepp_module_maps_add()
	links { "eepp-maps-static" }
	defines { "EE_MAPS_STATIC" }
	includedirs { "src/modules/maps/include/", "src/modules/maps/src/" }
end

function eepp_module_physics_add()
	links { "eepp-physics-static", "chipmunk-static" }
	defines { "EE_PHYSICS_STATIC" }
	includedirs { "src/modules/physics/include/", "src/modules/physics/src/" }
end

function vfs_sftp_enabled()
	-- Enabled by default; emscripten has no raw sockets or processes for SSH.
	return _OPTIONS["without-vfs-sftp"] == nil and not os.is_real("emscripten")
end

local function efsw_link()
	links { "efsw-static" }
	-- The native Haiku backend uses the node monitor and BLooper from libbe.
	if os.is_real("haiku") then
		links { "be" }
	end
end

function eepp_module_vfs_dependencies()
	efsw_link()
	includedirs { "src/modules/vfs/include/", "src/thirdparty/efsw/include" }
	-- VFS and efsw create threads directly; FreeBSD requires an explicit libpthread link.
	if os.is_real("bsd") then
		links { "pthread" }
	end
	-- The ssh_config evaluator (always built) resolves host names through Winsock.
	if os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
		links { "ws2_32" }
	end
	-- Haiku's resolver and socket APIs live in libnetwork, including the ssh_config evaluator.
	if os.is_real("haiku") then
		links { "network" }
	end
	-- efsw watches directories through FSEvents.
	if os.is_real("macosx") then
		links { "CoreFoundation.framework", "CoreServices.framework" }
	end
	if vfs_sftp_enabled() then
		defines { "EE_VFS_SFTP" }
		links { "libssh2-static" }
		if os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
			-- Like mbedtls below: eepp.dll does not export the zlib that libssh2 uses.
			links { "zlib-static", "ws2_32", "crypt32", "bcrypt" }
			-- libssh2 calls mbedtls directly. ELF and Mach-O builds of eepp export it, so linking a
			-- second copy would duplicate (and interpose) its globals; eepp.dll does not export it.
			if not _OPTIONS["with-openssl"] then
				links { "mbedtls-static" }
			end
		end
		if _OPTIONS["with-openssl"] then
			-- libssh2's OpenSSL backend calls libcrypto directly.
			local windows = os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64")
			links { get_backend_link_name( windows and "libcrypto" or "crypto" ) }
		end
	end
end

function eepp_module_eterm_add()
	includedirs { "src/modules/eterm/include/" }
	links { "eterm-static" }
	defines { "EE_ETERM_STATIC" }
end

function eepp_module_vfs_add()
	includedirs { "src/modules/vfs/include/", "src/thirdparty/efsw/include" }
	if vfs_sftp_enabled() then
		defines { "EE_VFS_SFTP" }
	end
	links { "eepp-vfs-static" }
	defines { "EE_VFS_STATIC" }
	eepp_module_vfs_dependencies()
end

local function shared_module_runtime_path( name )
	if os.is_real("linux") or os.is_real("bsd") or os.is_real("haiku") then
		linkoptions { "-Wl,-rpath,'$$ORIGIN'" }
		configuration "release"
			linkoptions { "-Wl,-soname,lib" .. name .. ".so" }
		configuration "debug"
			linkoptions { "-Wl,-soname,lib" .. name .. "-debug.so" }
		configuration {}
	elseif os.is_real("macosx") then
		configuration "release"
			linkoptions { "-Wl,-install_name,@rpath/lib" .. name .. ".dylib", "-Wl,-rpath,@loader_path" }
		configuration "debug"
			linkoptions { "-Wl,-install_name,@rpath/lib" .. name .. "-debug.dylib", "-Wl,-rpath,@loader_path" }
		configuration {}
	end
end

function build_eterm_module( shared )
	local name = shared and "eepp-eterm" or "eterm"
	project(shared and name or "eterm-static")
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/eterm/include/", "src/modules/eterm/src/", "src/thirdparty" }
		files { "src/modules/eterm/src/**.cpp" }
		defines { shared and "EE_ETERM_EXPORTS" or "EE_ETERM_STATIC" }
		if os_ishost("msys") then
			defines { "WINVER=0x0602" }
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		if shared then
			links { "eepp-shared" }
			add_mingw_runtime()
			if not os.is("windows") then
				buildoptions { "-fvisibility=hidden" }
			end
			if os.is_real("linux") or os.is_real("bsd") then
				links { "util", "pthread" }
			end
			shared_module_runtime_path( name )
			local library_path = "../libs/" .. os.get_real() .. "/"
			postsymlinklib(library_path, "bin/", name)
			postsymlinklib("../../libs/" .. os.get_real() .. "/", "bin/unit_tests/", name)
			configuration {}
		end
end

function build_vfs_module( shared )
	local name = shared and "eepp-vfs" or "eepp-vfs-static"
	project(name)
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/vfs/include/", "src/modules/vfs/src/", "src/thirdparty/efsw/include" }
		files { "src/modules/vfs/src/**.cpp" }
		defines { shared and "EE_VFS_EXPORTS" or "EE_VFS_STATIC" }
		if shared then
			eepp_module_vfs_dependencies()
			links { "eepp-shared" }
		end
		if vfs_sftp_enabled() then
			defines { "EE_VFS_SFTP" }
			includedirs { "src/thirdparty/libssh2/include" }
		else
			excludes { "src/modules/vfs/src/eepp/vfs/sftp/**.cpp" }
		end
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		if shared then
			add_mingw_runtime()
			shared_module_runtime_path( name )
			local library_path = "../libs/" .. os.get_real() .. "/"
			postsymlinklib(library_path, "bin/", name)
			postsymlinklib("../../libs/" .. os.get_real() .. "/", "bin/unit_tests/", name)
			configuration {}
		end
end

local function eepp_module_system_metrics_dependencies()
	if os.is_real("linux") then
		links { "pthread" }
	end
	if os.is("windows") then
		links { "psapi", "advapi32", "pdh", "iphlpapi" }
	end
	if os.is("macosx") then
		links { "CoreFoundation.framework", "IOKit.framework" }
	end
end

function eepp_module_system_metrics_add( shared )
	includedirs { "src/modules/system-metrics/include" }
	if shared then
		links { "eepp-system-metrics" }
	else
		links { "eepp-system-metrics-static" }
		defines { "EE_SYSTEM_METRICS_STATIC" }
		eepp_module_system_metrics_dependencies()
	end
end

local function build_system_metrics_module( shared )
	local name = shared and "eepp-system-metrics" or "eepp-system-metrics-static"
	project(name)
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		defines { shared and "EE_SYSTEM_METRICS_EXPORTS" or "EE_SYSTEM_METRICS_STATIC" }
		includedirs { "include", "src/modules/system-metrics/include" }
		files { "src/modules/system-metrics/src/processcollector.cpp" }
		if os.is_real("linux") then
			files { "src/modules/system-metrics/src/platform/linux/*.cpp" }
		end
		if os.is("windows") then
			files { "src/modules/system-metrics/src/platform/windows/*.cpp" }
		end
		if os.is("macosx") then
			files { "src/modules/system-metrics/src/platform/macos/*.cpp" }
		end
		if os.is("bsd") then
			files { "src/modules/system-metrics/src/platform/freebsd/*.cpp" }
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		set_targetdir("libs/" .. os.get_real() .. "/")
		if shared then
			links { "eepp-shared" }
			eepp_module_system_metrics_dependencies()
			add_mingw_runtime()
			if not os.is("windows") then
				buildoptions { "-fvisibility=hidden" }
			end
			shared_module_runtime_path( name )
			postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", name)
		end
end

local systemaudio_enabled = not _OPTIONS["without-systemaudio"]
local systemaudio_root = "src/modules/systemaudio/"
local systemaudio_include = systemaudio_root .. "include"
local systemaudio_src = systemaudio_root .. "src/eepp/systemaudio/"

local function add_systemaudio()
	includedirs { systemaudio_include }
	links { "eepp-systemaudio-static" }
end

local function build_systemaudio_module()
	project "eepp-systemaudio-static"
		kind "StaticLib"
		language "C++"
		includedirs { "include", systemaudio_include }
		files { systemaudio_src .. "*.cpp", systemaudio_src .. "backend/*.cpp" }
		if linux_or_bsd then
			files { systemaudio_src .. "backend/pulseaudio/*.cpp" }
			defines { "EE_SYSTEMAUDIO_PULSE" }
			includedirs { "src/thirdparty/pulseaudio/include" }
		end
		set_targetdir("libs/" .. os.get_real() .. "/")
		build_base_cpp_configuration( "eepp-systemaudio-static" )
		configuration {}
end

-- The X11 and D-Bus backends load their libraries at runtime, with the headers they need in
-- thirdparty or in the modules, so building them needs no development packages.
local globalshortcuts_x11 = linux_or_bsd and not _OPTIONS["without-globalshortcuts-x11"]
local globalshortcuts_portal = linux_or_bsd and not _OPTIONS["without-globalshortcuts-wayland"]

local function eepp_module_dbus_headers()
	includedirs { "src/modules/dbus/include" }
end

local function eepp_module_xcb_headers()
	includedirs { "src/modules/xcb/include", "src/thirdparty/xcb/include" }
end

local function globalshortcuts_x11_headers()
	eepp_module_xcb_headers()
	includedirs { "src/modules/globalshortcuts/src", "src/thirdparty/xkbcommon/include" }
end

local function build_dbus_module()
	project "eepp-dbus-static"
		kind "StaticLib"
		language "C++"
		includedirs { "include" }
		eepp_module_dbus_headers()
		files { "src/modules/dbus/src/**.cpp" }
		build_base_cpp_configuration( "eepp-dbus-static" )
		configuration {}
		buildoptions { "-fvisibility=hidden" }
		set_targetdir("libs/" .. os.get_real() .. "/")
end

local function eepp_module_globalshortcuts_dependencies()
	if globalshortcuts_portal then
		eepp_module_dbus_link()
	end
	if os.is("windows") then
		links { "user32" }
	end
	if os.is_real("macosx") then
		links { "Carbon.framework", "CoreFoundation.framework" }
	end
	if os.is_real("bsd") then
		links { "pthread" }
	end
end

function eepp_module_globalshortcuts_add( shared )
	includedirs { "src/modules/globalshortcuts/include" }
	if shared then
		links { "eepp-globalshortcuts" }
	else
		links { "eepp-globalshortcuts-static" }
		defines { "EE_GLOBALSHORTCUTS_STATIC" }
		eepp_module_globalshortcuts_dependencies()
	end
end

function build_globalshortcuts_module( shared )
	local name = shared and "eepp-globalshortcuts" or "eepp-globalshortcuts-static"
	project(name)
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		defines { shared and "EE_GLOBALSHORTCUTS_EXPORTS" or "EE_GLOBALSHORTCUTS_STATIC" }
		includedirs { "include", "src/modules/globalshortcuts/include",
					"src/modules/globalshortcuts/src", "src/thirdparty" }
		files { "src/modules/globalshortcuts/src/**.cpp" }
		if globalshortcuts_x11 then
			defines { "EE_GLOBALSHORTCUTS_X11" }
			globalshortcuts_x11_headers()
		end
		if globalshortcuts_portal then
			defines { "EE_GLOBALSHORTCUTS_PORTAL" }
			eepp_module_dbus_headers()
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		if shared then
			links { "eepp-shared" }
			eepp_module_globalshortcuts_dependencies()
			add_mingw_runtime()
			if not os.is("windows") then
				buildoptions { "-fvisibility=hidden" }
			end
			shared_module_runtime_path( name )
			local library_path = "../libs/" .. os.get_real() .. "/"
			postsymlinklib(library_path, "bin/", name)
		end
end

-- The backends support X11, Wayland, Windows, macOS and Haiku.
local clipboard_enabled = ( linux_or_bsd or os.is("windows") or os.is_real("macosx") or os.is_real("haiku") ) and not _OPTIONS["without-clipboard"]
local clipboard_src = "src/modules/clipboard/src/"

local function clipboard_x11_headers()
	eepp_module_xcb_headers()
	includedirs { clipboard_src }
end

local function eepp_module_clipboard_dependencies()
	if os.is("windows") then
		links { "ole32", "shell32", "user32", "uuid", "windowscodecs" }
	end
	if os.is_real("macosx") then
		links { "AppKit.framework" }
	end
	if os.is_real("haiku") then
		links { "be", "translation" }
	end
	if os.is_real("bsd") then
		links { "pthread" }
	end
end

function eepp_module_clipboard_add( shared )
	includedirs { "src/modules/clipboard/include" }
	if shared then
		links { "eepp-clipboard" }
	else
		links { "eepp-clipboard-static" }
		defines { "EE_CLIPBOARD_STATIC" }
		eepp_module_clipboard_dependencies()
	end
end

local function build_clipboard_module( shared )
	local name = shared and "eepp-clipboard" or "eepp-clipboard-static"
	project(name)
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		defines { shared and "EE_CLIPBOARD_EXPORTS" or "EE_CLIPBOARD_STATIC" }
		includedirs { "include", "src/modules/clipboard/include", "src/thirdparty" }
		files { clipboard_src .. "**.cpp", "src/modules/clipboard/include/**.hpp" }
		includedirs { clipboard_src }
		if linux_or_bsd then
			defines { "EE_CLIPBOARD_X11", "EE_CLIPBOARD_WAYLAND" }
			clipboard_x11_headers()
			includedirs { "src/thirdparty/wayland/include" }
		end
		if os.is_real("macosx") then
			-- The AppKit backend is Objective-C++; the C++ sources compile unchanged as such.
			files { clipboard_src .. "**.mm" }
			buildoptions { "-x objective-c++" }
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		if shared then
			links { "eepp-shared" }
			eepp_module_clipboard_dependencies()
			add_mingw_runtime()
			if not os.is("windows") then
				buildoptions { "-fvisibility=hidden" }
			end
			shared_module_runtime_path( name )
			postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", name)
		end
end

local systray_sni = linux_or_bsd and not _OPTIONS["without-systray-sni"]
local systray_xembed = linux_or_bsd and not _OPTIONS["without-systray-xembed"]

local function eepp_module_systray_dependencies()
	if systray_sni then
		eepp_module_dbus_link()
	end
	if os.is("windows") then
		links { "shell32", "user32", "gdi32" }
	end
	if os.is_real("macosx") then
		links { "AppKit.framework" }
	end
	if os.is_real("haiku") then
		links { "be" }
	end
	if os.is_real("bsd") then
		links { "pthread" }
	end
end

function eepp_module_systray_add( shared )
	includedirs { "src/modules/systray/include" }
	if shared then
		links { "eepp-systray" }
	else
		links { "eepp-systray-static" }
		defines { "EE_SYSTRAY_STATIC" }
		eepp_module_systray_dependencies()
	end
end

function build_systray_deskbar_addon()
	local name = "eepp-systray-deskbar"
	project(name)
		kind "SharedLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "src/modules/systray/src/eepp/systray/platform/haiku" }
		files { "src/modules/systray/deskbar/*.cpp" }
		links { "be" }
		build_base_cpp_configuration( name, false )
		configuration {}
		postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", name)
		buildoptions { "-fvisibility=hidden" }
end

if os.is_real("haiku") and _ACTION == "gmake" then
	-- Premake 4 derives build dependencies from links. Deskbar loads this add-on itself.
	local get_dependencies = premake.getdependencies
	function premake.getdependencies( project )
		local dependencies = get_dependencies( project )
		if project.name == "eepp-systray" or project.name == "eepp-systray-static" then
			table.insert( dependencies, premake.findproject( "eepp-systray-deskbar" ) )
		end
		return dependencies
	end
end

function build_systray_module( shared )
	local name = shared and "eepp-systray" or "eepp-systray-static"
	project(name)
		kind(shared and "SharedLib" or "StaticLib")
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		defines { shared and "EE_SYSTRAY_EXPORTS" or "EE_SYSTRAY_STATIC" }
		includedirs { "include", "src/modules/systray/include", "src/modules/systray/src",
					"src/thirdparty" }
		files { "src/modules/systray/src/**.cpp" }
		if systray_sni then
			defines { "EE_SYSTRAY_SNI" }
			eepp_module_dbus_headers()
		end
		if systray_xembed then
			defines { "EE_SYSTRAY_XEMBED" }
			eepp_module_xcb_headers()
		end
		if os.is_real("macosx") then
			-- The AppKit backend is Objective-C++; the C++ sources compile unchanged as such.
			files { "src/modules/systray/src/**.mm" }
			buildoptions { "-x objective-c++" }
		end
		build_base_cpp_configuration( name, shared )
		configuration {}
		if shared then
			links { "eepp-shared" }
			eepp_module_systray_dependencies()
			add_mingw_runtime()
			if not os.is("windows") then
				buildoptions { "-fvisibility=hidden" }
			end
			shared_module_runtime_path( name )
			local library_path = "../libs/" .. os.get_real() .. "/"
			postsymlinklib(library_path, "bin/", name)
		end
end

function eepp_module_backward_add( ecode_mode )
	files { "src/modules/backward/src/backward.cpp" }
	includedirs { "src/thirdparty" }
	if ecode_mode then
		defines { "EE_BACKWARD_ECODE_MODE" }
	end
	configuration {}
	if os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
		links { "dbghelp", "psapi" }
	end
	if os.is_real("linux") or os.is_real("bsd") then
		linkoptions { "-rdynamic" }
	end
	if os.is_real("linux") then
		if os_findlib("dw") then
			links { "dw" }
			defines { "EE_BACKWARD_HAS_DW" }
		end
	end
	configuration {}
end

function build_eepp( build_name )

	if linux_or_bsd then
		eepp_module_dbus_headers()
	end

	includedirs {
		"include",
		"src",
		"src/thirdparty",
		"include/eepp/thirdparty",
		"src/thirdparty/freetype2/include",
		"src/thirdparty/zlib",
		"src/thirdparty/libogg/include",
		"src/thirdparty/libvorbis/include",
		"src/thirdparty/mbedtls/include",
		"src/thirdparty/pcre2/src",
		"src/thirdparty/oniguruma",
		"src/thirdparty/libwebp/src",
		"src/thirdparty/SheenBidi/Headers",
		"src/thirdparty/SheenBidi/Headers/SheenBidi",
		"src/thirdparty/brotli/include",
	}

	defines { "PCRE2_STATIC", "PCRE2_CODE_UNIT_WIDTH=8", "ONIG_STATIC" }

	if not _OPTIONS["without-mojoal"] then
		defines { "AL_LIBTYPE_STATIC", "EE_MOJOAL" }
		includedirs { "src/thirdparty/mojoAL" }
	end

	set_macos_and_ios_config()
	set_ios_config()
	set_apple_config()

	add_static_links()

	if not is_vs() then
		buildoptions{ "-std=c++20" }
	else
		buildoptions{ "/std:c++20", "/utf-8", "/bigobj", "/Zc:preprocessor" }
	end

	if os.is_real("mingw32") or os.is_real("mingw64") or os.is_real("windows") then
		files { "src/eepp/system/platform/win/*.cpp" }
		files { "src/eepp/network/platform/win/*.cpp" }
	else
		files { "src/eepp/system/platform/posix/*.cpp" }
		files { "src/eepp/network/platform/unix/*.cpp" }
	end

	if os.is_real("windows") then
		links { "bcrypt" }
	end

	files { "src/eepp/core/*.cpp",
			"src/eepp/math/*.cpp",
			"src/eepp/system/*.cpp",
			"src/eepp/audio/*.cpp",
			"src/eepp/graphics/*.cpp",
			"src/eepp/graphics/renderer/*.cpp",
			"src/eepp/window/*.cpp",
			"src/eepp/window/platform/*.cpp",
			"src/eepp/window/draganddrop/*.cpp",
			"src/eepp/window/backend/*.cpp",
			"src/eepp/network/*.cpp",
			"src/eepp/network/ssl/*.cpp",
			"src/eepp/network/http/*.cpp",
			"src/eepp/scene/*.cpp",
			"src/eepp/scene/actions/*.cpp",
			"src/eepp/ui/*.cpp",
			"src/eepp/ui/icons/*.cpp",
			"src/eepp/ui/accessibility/*.cpp",
			"src/eepp/ui/abstract/*.cpp",
			"src/eepp/ui/models/*.cpp",
			"src/eepp/ui/css/*.cpp",
			"src/eepp/ui/doc/*.cpp",
			"src/eepp/ui/doc/languages/*.cpp",
			"src/eepp/ui/tools/*.cpp"
	}

	check_ssl_support()

	if _OPTIONS["with-backend"] == "SDL3" then
		add_sdl3()
	else
		add_sdl2()
	end

	if _OPTIONS["with-dynamic-freetype"] and os_findlib("freetype") then
		table.insert( link_list, get_backend_link_name( "freetype" ) )
	end

	multiple_insert( link_list, os_links )

	links { link_list }

	build_link_configuration( build_name )

	configuration "emscripten"
		if _OPTIONS["force-gles1"] then
			defines{ "EE_GLES1_DEFAULT" }
		end
end

function set_targetdir( dir )
	if mingw_sdk_dir then
		targetdir(build_output .. dir:gsub("^libs/windows/", "libs/windows/x86_64/"))
	elseif os.is_real("ios") then
		targetdir(dir .. get_ios_arch() .. "/" )
	else
		targetdir(dir)
	end
end

solution "eepp"
	targetdir(build_output .. "bin/")
	if mingw_sdk_dir then
		configurations { "release" }
		includedirs { sdk_sdl_dir .. "include/" }
		libdirs { sdk_sdl_dir .. "lib/", build_output .. "libs/windows/x86_64/thirdparty/" }
	else
		configurations { "debug", "release" }
	end

	if os.is_real("ios") then
		location("./make/" .. _OPTIONS.platform .. "/" )
		objdir("obj/" .. os.get_real() .. "/" .. get_ios_arch() .. "/" )
	else
		location(build_output .. "make/" .. os.get_real() .. "/")
		-- Instrumented objects can't be mixed with the others: keep both to not rebuild on each switch.
		objdir(build_output .. "obj/" .. os.get_real() .. "/" .. ( _OPTIONS["address-sanitizer"] and "asan/" or "" ))
	end

	generate_os_links()
	parse_args()
	_OPTIONS["with-backend"] = select_backend()
	backends = { _OPTIONS["with-backend"] }
	if os.is_real("haiku") and table.contains(backends, "SDL3") then
		local cflags = popen("pkg-config --cflags sdl3"):gsub("%s+$", "")
		local libdir = popen("pkg-config --variable=libdir sdl3"):gsub("%s+$", "")
		if libdir ~= "" then
			buildoptions { cflags }
			libdirs { libdir }
		end
	end

	if os.is_real("bsd") then
		-- The ports gcc searched /usr/local by default, clang (the default
		-- toolchain on FreeBSD) must be pointed to the ports tree explicitly.
		-- As a system directory, like premake5's externalincludedirs: searched after every
		-- project directory, so bundled libraries win over older ports of them (brotli).
		buildoptions { "-isystem /usr/local/include" }
		libdirs { "/usr/local/lib" }
	end

	if os.is_real("macosx") then
		defines { "GL_SILENCE_DEPRECATION" }
	elseif os.is_real("ios") then
		defines { "GLES_SILENCE_DEPRECATION" }
	end

	project "SOIL2-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/SOIL2/src/SOIL2/*.c" }
		includedirs { "src/thirdparty/SOIL2" }
		build_base_configuration( "SOIL2" )

	if glew_enabled() then
		project "glew-static"
			kind "StaticLib"
			language "C"
			defines { "GLEW_NO_GLU", "GLEW_STATIC" }
			set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
			files { "src/thirdparty/glew/*.c" }
			includedirs { "include/thirdparty/glew" }
			build_base_configuration( "glew" )
	end

	project "mbedtls-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		includedirs { "src/thirdparty/mbedtls/include/" }
		files { "src/thirdparty/mbedtls/library/*.c" }
		build_base_configuration( "mbedtls" )

	project "vorbis-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		includedirs { "src/thirdparty/libvorbis/lib/", "src/thirdparty/libogg/include", "src/thirdparty/libvorbis/include" }
		files { "src/thirdparty/libogg/**.c", "src/thirdparty/libvorbis/**.c" }
		build_base_configuration( "vorbis" )

	project "pugixml-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/pugixml/*.cpp" }
		build_base_cpp_configuration( "pugixml" )

	project "simdutf-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/simdutf/simdutf.cpp" }
		includedirs { "src/thirdparty/simdutf" }
		build_base_cpp_configuration( "simdutf" )

	project "zlib-static"
		kind "StaticLib"
		language "C"
		defines { "_LARGEFILE64_SOURCE" }
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/zlib/*.c" }
		build_base_configuration( "zlib" )

	project "libzip-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/libzip/*.c" }
		if os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
			files { "src/thirdparty/libzip/win32/*.c" }
		else
			files { "src/thirdparty/libzip/posix/*.c" }
		end
		includedirs { "src/thirdparty/libzip", "src/thirdparty/zlib" }
		build_base_configuration( "libzip" )

	project "libpng-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/libpng/**.c" }
		includedirs { "src/thirdparty/libpng/include" }
		build_base_configuration( "libpng" )

	project "libwebp-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/libwebp/**.c" }
		includedirs { "src/thirdparty/libwebp" }
		build_base_configuration( "libwebp" )

	project "freetype-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		defines { "FT2_BUILD_LIBRARY" }
		files { "src/thirdparty/freetype2/src/**.c" }
		includedirs { "src/thirdparty/freetype2/include", "src/thirdparty/libpng", "src/thirdparty/brotli/include" }
		build_base_configuration( "freetype" )

	project "pcre2-8-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		defines { "HAVE_CONFIG_H", "PCRE2_STATIC", "PCRE2_CODE_UNIT_WIDTH=8" }
		files {
			'src/thirdparty/pcre2/src/pcre2_auto_possess.c',
			'src/thirdparty/pcre2/src/pcre2_chartables.c',
			'src/thirdparty/pcre2/src/pcre2_chkdint.c',
			'src/thirdparty/pcre2/src/pcre2_compile.c',
			'src/thirdparty/pcre2/src/pcre2_compile_cgroup.c',
			'src/thirdparty/pcre2/src/pcre2_compile_class.c',
			'src/thirdparty/pcre2/src/pcre2_config.c',
			'src/thirdparty/pcre2/src/pcre2_context.c',
			'src/thirdparty/pcre2/src/pcre2_convert.c',
			'src/thirdparty/pcre2/src/pcre2_dfa_match.c',
			'src/thirdparty/pcre2/src/pcre2_error.c',
			'src/thirdparty/pcre2/src/pcre2_extuni.c',
			'src/thirdparty/pcre2/src/pcre2_find_bracket.c',
			'src/thirdparty/pcre2/src/pcre2_maketables.c',
			'src/thirdparty/pcre2/src/pcre2_match.c',
			'src/thirdparty/pcre2/src/pcre2_match_data.c',
			'src/thirdparty/pcre2/src/pcre2_match_next.c',
			'src/thirdparty/pcre2/src/pcre2_newline.c',
			'src/thirdparty/pcre2/src/pcre2_ord2utf.c',
			'src/thirdparty/pcre2/src/pcre2_pattern_info.c',
			'src/thirdparty/pcre2/src/pcre2_script_run.c',
			'src/thirdparty/pcre2/src/pcre2_serialize.c',
			'src/thirdparty/pcre2/src/pcre2_string_utils.c',
			'src/thirdparty/pcre2/src/pcre2_study.c',
			'src/thirdparty/pcre2/src/pcre2_substitute.c',
			'src/thirdparty/pcre2/src/pcre2_substring.c',
			'src/thirdparty/pcre2/src/pcre2_tables.c',
			'src/thirdparty/pcre2/src/pcre2_ucd.c',
			'src/thirdparty/pcre2/src/pcre2_valid_utf.c',
			'src/thirdparty/pcre2/src/pcre2_xclass.c',
		}
		if not os.is_real("emscripten") and not os.is_real("ios") then
			files { 'src/thirdparty/pcre2/src/pcre2_jit_compile.c' }
		end
		includedirs { "src/thirdparty/pcre2/src" }
		build_base_configuration( "pcre2-8" )

	project "oniguruma-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files {
			'src/thirdparty/oniguruma/regcomp.c',
			'src/thirdparty/oniguruma/regenc.c',
			'src/thirdparty/oniguruma/regerror.c',
			'src/thirdparty/oniguruma/regext.c',
			'src/thirdparty/oniguruma/regexec.c',
			'src/thirdparty/oniguruma/regparse.c',
			'src/thirdparty/oniguruma/regsyntax.c',
			'src/thirdparty/oniguruma/regtrav.c',
			'src/thirdparty/oniguruma/regversion.c',
			'src/thirdparty/oniguruma/st.c',
			'src/thirdparty/oniguruma/reggnu.c',
			'src/thirdparty/oniguruma/regposerr.c',
			'src/thirdparty/oniguruma/regposix.c',
			'src/thirdparty/oniguruma/mktable.c',
			'src/thirdparty/oniguruma/ascii.c',
			'src/thirdparty/oniguruma/euc_jp.c',
			'src/thirdparty/oniguruma/euc_tw.c',
			'src/thirdparty/oniguruma/euc_kr.c',
			'src/thirdparty/oniguruma/sjis.c',
			'src/thirdparty/oniguruma/big5.c',
			'src/thirdparty/oniguruma/gb18030.c',
			'src/thirdparty/oniguruma/koi8.c',
			'src/thirdparty/oniguruma/koi8_r.c',
			'src/thirdparty/oniguruma/cp1251.c',
			'src/thirdparty/oniguruma/iso8859_1.c',
			'src/thirdparty/oniguruma/iso8859_2.c',
			'src/thirdparty/oniguruma/iso8859_3.c',
			'src/thirdparty/oniguruma/iso8859_4.c',
			'src/thirdparty/oniguruma/iso8859_5.c',
			'src/thirdparty/oniguruma/iso8859_6.c',
			'src/thirdparty/oniguruma/iso8859_7.c',
			'src/thirdparty/oniguruma/iso8859_8.c',
			'src/thirdparty/oniguruma/iso8859_9.c',
			'src/thirdparty/oniguruma/iso8859_10.c',
			'src/thirdparty/oniguruma/iso8859_11.c',
			'src/thirdparty/oniguruma/iso8859_13.c',
			'src/thirdparty/oniguruma/iso8859_14.c',
			'src/thirdparty/oniguruma/iso8859_15.c',
			'src/thirdparty/oniguruma/iso8859_16.c',
			'src/thirdparty/oniguruma/utf8.c',
			'src/thirdparty/oniguruma/utf16_be.c',
			'src/thirdparty/oniguruma/utf16_le.c',
			'src/thirdparty/oniguruma/utf32_be.c',
			'src/thirdparty/oniguruma/utf32_le.c',
			'src/thirdparty/oniguruma/unicode.c',
			'src/thirdparty/oniguruma/unicode_fold_data.c',
			'src/thirdparty/oniguruma/unicode_fold1_key.c',
			'src/thirdparty/oniguruma/unicode_fold2_key.c',
			'src/thirdparty/oniguruma/unicode_fold3_key.c',
			'src/thirdparty/oniguruma/onig_init.c',
			'src/thirdparty/oniguruma/unicode_unfold_key.c',
		}
		defines { "ONIG_STATIC" }
		includedirs { "src/thirdparty/oniguruma" }
		build_base_configuration( "oniguruma" )

	if not _OPTIONS["without-text-shaper"] then
		project "harfbuzz-static"
			kind "StaticLib"
			language "C++"
			set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
			defines { "HAVE_CONFIG_H" }
			-- harfbuzz.cc is upstream's single-unit build and includes every other source. It does
			-- about a quarter of the total work, so it is faster on machines with few cores; with 8+
			-- threads the separate sources compile in parallel and finish sooner.
			if num_cpus() >= 8 then
				files { "src/thirdparty/harfbuzz/**.cc" }
				excludes { "src/thirdparty/harfbuzz/harfbuzz.cc" }
			else
				files { "src/thirdparty/harfbuzz/harfbuzz.cc" }
			end
			includedirs { "src/thirdparty/freetype2/include", "src/thirdparty/harfbuzz" }
			build_base_cpp_configuration( "harfbuzz" )
			if is_vs() then
				buildoptions{ "/bigobj" }
			end

			if os.is("windows") and not is_vs() then
				if mingw_sdk_toolchain ~= "llvm-mingw-ucrt" then
					buildoptions{ "-Wa,-mbig-obj" }
				end
				linkoptions { "-Wl,--export-all-symbols" }
			end

		project "SheenBidi-static"
			kind "StaticLib"
			language "C"
			set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
			files { "src/thirdparty/SheenBidi/Source/**.c" }
			includedirs { "src/thirdparty/SheenBidi/Headers" }
			build_base_configuration( "sheenbidi" )
	end

	project "chipmunk-static"
		kind "StaticLib"

		if is_vs() then
			language "C++"
			buildoptions { "/TP" }
		else
			language "C"
		end

		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/chipmunk/*.c", "src/thirdparty/chipmunk/constraints/*.c" }
		includedirs { "src/modules/physics/include/eepp/thirdparty/chipmunk" }
		build_base_configuration( "chipmunk" )

	project "jpeg-compressor-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/jpeg-compressor/*.cpp" }
		build_base_cpp_configuration( "jpeg-compressor" )

	project "imageresampler-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/imageresampler/*.cpp" }
		build_base_cpp_configuration( "imageresampler" )

	if not _OPTIONS["without-mojoal"] then
		project "mojoal-static"
			kind "StaticLib"
			language "C"
			defines {"AL_LIBTYPE_STATIC", "EE_MOJOAL" }
			set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
			if _OPTIONS["with-backend"] == "SDL3" then
				includedirs { "src/thirdparty/mojoAL-SDL3", "src/thirdparty/mojoAL-SDL3/AL" }
				files { "src/thirdparty/mojoAL-SDL3/*.c" }
			else
				includedirs { "src/thirdparty/mojoAL" }
				files { "src/thirdparty/mojoAL/*.c" }
			end
			build_base_configuration( "mojoal" )
	end

	project "brotli-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		includedirs { "src/thirdparty/brotli/include", "src/thirdparty/brotli/include/brotli" }
		files { "src/thirdparty/brotli/**.c" }
		build_base_configuration( "brotli" )

	project "md4c-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/md4c/**.c" }
		build_base_configuration( "md4c" )

	project "libyaml-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		defines { "HAVE_CONFIG_H", "YAML_DECLARE_STATIC" }
		files { "src/thirdparty/libyaml/**.c" }
		includedirs { "src/thirdparty/libyaml/include" }
		build_base_configuration( "libyaml" )

	project "tinyexpr-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/tinyexpr/tinyexpr.c" }
		build_base_configuration( "tinyexpr" )

	project "gumbo-parser-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		files { "src/thirdparty/gumbo-parser/**.c" }
		if is_vs() then
			includedirs { "src/thirdparty/gumbo-parser/visualc/include/" }
		end
		build_base_configuration( "gumbo-parser" )

	project "efsw-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty/efsw/src" }
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end

		if os.is("windows") then
			osfiles = "src/thirdparty/efsw/src/efsw/platform/win/*.cpp"
		else
			osfiles = "src/thirdparty/efsw/src/efsw/platform/posix/*.cpp"
		end

		files { "src/thirdparty/efsw/src/efsw/*.cpp", osfiles }

		if os.is("windows") then
			excludes {
				"src/thirdparty/efsw/src/efsw/WatcherKqueue.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherFSEvents.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherKqueue.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherFSEvents.cpp"
			}
		elseif os.is("linux") then
			excludes {
				"src/thirdparty/efsw/src/efsw/WatcherKqueue.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherFSEvents.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherWin32.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherKqueue.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherWin32.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherFSEvents.cpp"
			}
		elseif os.is("macosx") then
			excludes {
				"src/thirdparty/efsw/src/efsw/WatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherWin32.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherWin32.cpp"
			}
		elseif os.is("freebsd") then
			excludes {
				"src/thirdparty/efsw/src/efsw/WatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherWin32.cpp",
				"src/thirdparty/efsw/src/efsw/WatcherFSEvents.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherInotify.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherWin32.cpp",
				"src/thirdparty/efsw/src/efsw/FileWatcherFSEvents.cpp"
			}
		end

		build_base_cpp_configuration( "efsw" )

	project "eepp-maps-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/maps/include/", "src/modules/maps/src/" }
		files { "src/modules/maps/src/**.cpp" }
		defines { "EE_MAPS_STATIC" }
		if _OPTIONS["with-static-eepp"] then
			defines { "EE_STATIC" }
		end
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		build_base_cpp_configuration( "eepp-maps-static" )

	project "eepp-maps"
		kind "SharedLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/maps/include/", "src/modules/maps/src/" }
		files { "src/modules/maps/src/**.cpp" }
		links { "eepp-shared" }
		defines { "EE_MAPS_EXPORTS" }
		if _OPTIONS["with-static-eepp"] then
			defines { "EE_STATIC" }
		end
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		build_base_cpp_configuration( "eepp-maps" )
		configuration {}
		add_mingw_runtime()
		postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", "eepp-maps" )

	project "eepp-physics-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/physics/include/","src/modules/physics/src/" }
		files { "src/modules/physics/src/**.cpp", "src/eepp/physics/constraints/*.cpp" }
		defines { "EE_PHYSICS_STATIC" }
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		if os.is_real("mingw32") or os.is_real("mingw64") then
			links { "winpthread" }
		end
		build_base_cpp_configuration( "eepp-physics-static" )

	project "eepp-physics"
		kind "SharedLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/physics/include/","src/modules/physics/src/" }
		files { "src/modules/physics/src/**.cpp", "src/eepp/physics/constraints/*.cpp" }
		links { "chipmunk-static", "eepp-shared" }
		defines { "EE_PHYSICS_EXPORTS" }
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		build_base_cpp_configuration( "eepp-physics" )
		configuration {}
		add_mingw_runtime()
		if not dynamic_mingw_runtime and not is_vs() and
		   ( os.is_real("mingw32") or os.is_real("mingw64") or os.is_real("windows") ) then
			-- Keep the embedded runtime private while preserving the existing Chipmunk exports.
			linkoptions { "-Wl,--exclude-libs,libgcc.a:libgcc_eh.a:libstdc++.a:libwinpthread.a" }
		end
		postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", "eepp-physics" )

	build_eterm_module( false )
	if not os.is_real("emscripten") then
		build_eterm_module( true )
	end

	if vfs_sftp_enabled() then
	project "libssh2-static"
		kind "StaticLib"
		language "C"
		set_targetdir("libs/" .. os.get_real() .. "/thirdparty/")
		includedirs { "src/thirdparty/libssh2/include", "src/thirdparty/libssh2/src" }
		files { "src/thirdparty/libssh2/src/*.c" }
		defines { "HAVE_CONFIG_H", "LIBSSH2_HAVE_ZLIB" }
		if _OPTIONS["with-openssl"] then
			defines { "LIBSSH2_OPENSSL" }
		else
			defines { "LIBSSH2_MBEDTLS" }
			-- mbedTLS has no Ed25519/X25519: Monocypher provides them (mbedtls_ed25519.c).
			includedirs { "src/thirdparty/mbedtls/include", "src/thirdparty/monocypher" }
			files { "src/thirdparty/monocypher/*.c" }
		end
		build_base_configuration( "libssh2" )
	end

	-- Remote file watching helper consumed by the eepp-vfs sftp:// watch backend. It only depends on
	-- efsw and is normally deployed on the remote host.
	project "efsw-agent"
		kind "ConsoleApp"
		language "C++"
		targetdir(build_output .. "bin/")
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty/efsw/src" }
		files { "src/thirdparty/efsw/src/agent/*.cpp" }
		efsw_link()
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		end
		if not os.is("windows") and not os.is("haiku") then
			links { "pthread" }
		end
		add_mingw_runtime()
		if os.is_real("macosx") then
			links { "CoreFoundation.framework", "CoreServices.framework" }
		end
		build_base_cpp_configuration( "efsw-agent" )

	build_vfs_module( false )
	if not os.is_real("emscripten") then
		build_vfs_module( true )
	end
	if systemaudio_enabled then
		build_systemaudio_module()
	end
	build_system_metrics_module( false )
	if not os.is_real("emscripten") then
		build_system_metrics_module( true )
	end
	if linux_or_bsd then
		build_dbus_module()
		project "eepp-dbus-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/dbus/*.cpp" }
			eepp_module_dbus_headers()
			eepp_module_dbus_link()
			if os.is_real("bsd") then
				links { "pthread" }
			end
			build_link_configuration( "eepp-dbus-tests", false, false )
	end
	local clipboard_probe_enabled = clipboard_enabled and linux_or_bsd and
		not _OPTIONS["without-clipboard-probe"] and table.contains(backends, "SDL3")
	if clipboard_probe_enabled then
		project "eepp-clipboard-probe"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/clipboard/clipboard.cpp", "src/tests/clipboard/payloads.hpp" }
			build_link_configuration( "eepp-clipboard-probe", false, false )
			configuration {}
			links { get_backend_link_name("SDL3") }
		project "eepp-clipboard-x11-fixture"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/clipboard/x11.cpp" }
			clipboard_x11_headers()
			build_link_configuration( "eepp-clipboard-x11-fixture", false, false )
	end
	if clipboard_enabled then
		build_clipboard_module( false )
		build_clipboard_module( true )
		if clipboard_probe_enabled then
			local shared = not _OPTIONS["with-static-eepp"]
			project "eepp-clipboard-observer-tests"
				kind "ConsoleApp"
				language "C++"
				files { "src/tests/clipboard/observer.cpp" }
				eepp_module_clipboard_add( shared )
				eepp_module_systray_add( shared )
				clipboard_x11_headers()
				if os.is_real("bsd") then
					links { "pthread" }
				end
				build_link_configuration( "eepp-clipboard-observer-tests", false, false )
		end
		if not _OPTIONS["without-clipboard-probe"] then
			project "eepp-clipboard-driver"
				kind "ConsoleApp"
				language "C++"
				files { "src/tests/clipboard/driver.cpp" }
				eepp_module_clipboard_add( not _OPTIONS["with-static-eepp"] )
				if os.is_real("bsd") then
					links { "pthread" }
				end
				build_link_configuration( "eepp-clipboard-driver", false, false )
		end
	end
	-- The module is shared-only outside emscripten, and the driver needs threads.
	if not os.is_real("emscripten") then
		project "eepp-systray-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/systray/systray.cpp" }
			eepp_module_systray_add( not _OPTIONS["with-static-eepp"] )
			if os.is_real("bsd") then
				links { "pthread" }
			end
			build_link_configuration( "eepp-systray-tests", false, false )
	end
	build_globalshortcuts_module( false )
	if not os.is_real("emscripten") then
		build_globalshortcuts_module( true )
	end
	if os.is_real("haiku") then
		build_systray_deskbar_addon()
	end
	build_systray_module( false )
	if not os.is_real("emscripten") then
		build_systray_module( true )
	end
	if os.is("windows") then
		project "eepp-globalshortcuts-windows-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/globalshortcuts/windows.cpp" }
			eepp_module_globalshortcuts_add( not _OPTIONS["with-static-eepp"] )
			eepp_module_globalshortcuts_dependencies()
			build_link_configuration( "eepp-globalshortcuts-windows-tests", false, false )
	elseif os.is_real("macosx") then
		project "eepp-globalshortcuts-macos-spike"
			kind "ConsoleApp"
			language "C++"
			targetdir(build_output .. "bin/unit_tests")
			files { "src/tests/globalshortcuts/macos_spike.mm" }
			links { "AppKit.framework", "Carbon.framework" }
			build_base_cpp_configuration( "eepp-globalshortcuts-macos-spike" )
	elseif globalshortcuts_x11 then
		project "eepp-globalshortcuts-x11-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/globalshortcuts/x11.cpp" }
			eepp_module_globalshortcuts_add( not _OPTIONS["with-static-eepp"] )
			eepp_module_globalshortcuts_dependencies()
			globalshortcuts_x11_headers()
			build_link_configuration( "eepp-globalshortcuts-x11-tests", false, false )
	end
	if globalshortcuts_portal then
		project "eepp-globalshortcuts-wayland-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/globalshortcuts/wayland.cpp" }
			eepp_module_globalshortcuts_add( not _OPTIONS["with-static-eepp"] )
			eepp_module_dbus_headers()
			eepp_module_dbus_link()
			build_link_configuration( "eepp-globalshortcuts-wayland-tests", false, false )
	end

	project "languages-syntax-highlighting-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src/modules/languages-syntax-highlighting/src" }
		files { "src/modules/languages-syntax-highlighting/src/**.cpp" }
		if _OPTIONS["with-static-eepp"] then
			defines { "EE_STATIC" }
		end
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		else
			buildoptions{ "/std:c++20" }
		end
		build_base_cpp_configuration( "languages-syntax-highlighting" )
		-- Each definition is registered at most once, by code that is slow to optimize and gains
		-- nothing from it. The library must be linked after the objects that use the same inline
		-- functions, otherwise the linker could keep these unoptimized copies.
		configuration "release"
			if not is_vs() and not os.is_real("emscripten") then
				buildoptions { "-O0" }
			end

	if os.is_real("macosx") then
	project "eepp-macos-helper-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		includedirs { "include", "src" }
		files { "src/eepp/ui/platform/macos/macosmenubar.mm",
				"src/eepp/window/platform/macos/platformhelper.mm",
				"src/eepp/window/platform/macos/windowposition.mm",
				"src/eepp/ui/accessibility/accessibilitybackendmacos.mm",
				"src/eepp/system/fileassociation_macos.mm",
				"src/eepp/system/applications_macos.mm",
				"src/eepp/system/notification_macos.mm",
				"src/eepp/ui/icons/macosiconimage.mm",
				"src/eepp/window/draganddrop/cocoadraganddrop.mm" }
		buildoptions { "-x objective-c++" }
		if not is_vs() then
			buildoptions{ "-std=c++20" }
		end
		build_base_cpp_configuration( "eepp-macos-helper" )
	end

	-- Library
	if not _OPTIONS["disable-static-build"] then
	project "eepp-static"
		kind "StaticLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		build_eepp( "eepp-static" )
	end

	project "eepp-shared"
		kind "SharedLib"
		language "C++"
		set_targetdir("libs/" .. os.get_real() .. "/")
		build_eepp( "eepp" )
		postsymlinklib("../libs/" .. os.get_real() .. "/", "bin/", "eepp" )
		postsymlinklib("../../libs/" .. os.get_real() .. "/", "bin/unit_tests/", "eepp" )
		-- Bind calls between libeepp's own functions directly instead of through the PLT. ELF
		-- only: Mach-O and PE already bind them directly.
		if os.is_real("linux") or os.is_real("bsd") or os.is_real("haiku") then
			linkoptions { "-Wl,-Bsymbolic-functions" }
		end

	-- Examples
	project "eepp-external-shader"
		set_kind()
		language "C++"
		files { "src/examples/external_shader/*.cpp" }
		build_link_configuration( "eepp-external-shader", true )

	if os.is("linux") or os.is("windows") or os.is("macosx") then
		project "eepp-native-dnd-tests"
			kind "ConsoleApp"
			language "C++"
			files { "src/tests/native_drag_and_drop/main.cpp",
				"src/examples/native_drag_and_drop/native_drag_and_drop.cpp" }
			if os.is("linux") then
				files { "src/tests/native_drag_and_drop/x11.cpp",
					"src/tests/native_drag_and_drop/x11droptarget.cpp",
					"src/tests/native_drag_and_drop/wayland.cpp" }
				links { "dl" }
			elseif os.is("macosx") then
				files { "src/tests/native_drag_and_drop/macos.cpp" }
			else
				files { "src/tests/native_drag_and_drop/win32.cpp" }
				links { "shell32", "ole32", "uuid", "gdi32" }
			end
			build_link_configuration( "eepp-native-dnd-tests", true )
	end

	project "eepp-native-drag-and-drop"
		set_kind()
		language "C++"
		files { "src/examples/native_drag_and_drop/*.cpp" }
		build_link_configuration( "eepp-native-drag-and-drop", true )

	if table.contains( backends, "SDL3" ) and
		( os.is_real("linux") or os.is_real("bsd") or os.is_real("windows") or
		 os.is_real("mingw32") or os.is_real("mingw64") or os.is_real("macosx") ) then
		project "eepp-window-transparency"
			kind "ConsoleApp"
			language "C++"
			files { "src/examples/window_transparency/*.cpp" }
			build_link_configuration( "eepp-window-transparency", true )
	end

	project "eepp-empty-window"
		set_kind()
		language "C++"
		files { "src/examples/empty_window/*.cpp" }
		build_link_configuration( "eepp-empty-window", true )

	project "eepp-sound"
		kind "ConsoleApp"
		language "C++"
		files { "src/examples/sound/*.cpp" }
		build_link_configuration( "eepp-sound", true )

	project "eepp-sprites"
		set_kind()
		language "C++"
		files { "src/examples/sprites/*.cpp" }
		build_link_configuration( "eepp-sprites", true )

	project "eepp-fonts"
		set_kind()
		language "C++"
		files { "src/examples/fonts/*.cpp" }
		build_link_configuration( "eepp-fonts", true )

	project "eepp-vbo-fbo-batch"
		set_kind()
		language "C++"
		files { "src/examples/vbo_fbo_batch/*.cpp" }
		build_link_configuration( "eepp-vbo-fbo-batch", true )

	project "eepp-physics-demo"
		set_kind()
		language "C++"
		files { "src/examples/physics/*.cpp" }
		eepp_module_physics_add()
		build_link_configuration( "eepp-physics-demo", true )

	project "eepp-http-request"
		kind "ConsoleApp"
		language "C++"
		files { "src/examples/http_request/*.cpp" }
		includedirs { "src/thirdparty" }
		build_link_configuration( "eepp-http-request", true )

	project "eepp-ui-custom-widget"
		set_kind()
		language "C++"
		files { "src/examples/ui_custom_widget/*.cpp" }
		build_link_configuration( "eepp-ui-custom-widget", true )

	project "eepp-ui-charts"
		set_kind()
		language "C++"
		files { "src/examples/ui_charts/*.cpp" }
		build_link_configuration( "eepp-ui-charts", true )

	project "eepp-ui-hello-world"
		set_kind()
		language "C++"
		files { "src/examples/ui_hello_world/*.cpp" }
		build_link_configuration( "eepp-ui-hello-world", true )

	project "eepp-ui-rtl"
		set_kind()
		language "C++"
		files { "src/examples/ui_rtl/*.cpp" }
		build_link_configuration( "eepp-ui-rtl", true )

	project "eepp-ui-application-hello-world"
		set_kind()
		language "C++"
		files { "src/examples/ui_application_hello_world/*.cpp" }
		build_link_configuration( "eepp-ui-application-hello-world", true )

	project "eepp-ui-application-multi-window"
		set_kind()
		language "C++"
		files { "src/examples/ui_application_multi_window/*.cpp" }
		build_link_configuration( "eepp-ui-application-multi-window", true )

	if not os.is_real("emscripten") then
		project "eepp-systray-example"
			set_kind()
			language "C++"
			files { "src/examples/systray/*.cpp" }
			eepp_module_systray_add( not _OPTIONS["with-static-eepp"] )
			build_link_configuration( "eepp-systray-example", true )

		project "eepp-systray-agent"
			set_kind()
			language "C++"
			files { "src/examples/systray_agent/*.cpp" }
			eepp_module_systray_add( not _OPTIONS["with-static-eepp"] )
			build_link_configuration( "eepp-systray-agent", true )
	end

	project "eepp-ui-accessibility"
		set_kind()
		language "C++"
		files { "src/examples/ui_accessibility/*.cpp" }
		build_link_configuration( "eepp-ui-accessibility", true )

	project "eepp-ui-date-time-picker"
		set_kind()
		language "C++"
		files { "src/examples/ui_date_time_picker/*.cpp" }
		build_link_configuration( "eepp-ui-date-time-picker", true )

	project "eepp-ui-font-picker"
		set_kind()
		language "C++"
		files { "src/examples/ui_font_picker/*.cpp" }
		build_link_configuration( "eepp-ui-font-picker", true )

	project "eepp-ui-dropdownmodellist"
		set_kind()
		language "C++"
		files { "src/examples/ui_dropdownmodellist/*.cpp" }
		build_link_configuration( "eepp-ui-dropdownmodellist", true )

	project "eepp-ui-data-handling"
		set_kind()
		language "C++"
		files { "src/examples/ui_data_handling/*.cpp" }
		build_link_configuration( "eepp-ui-data-handling", true )

	project "eepp-ui-data-collections"
		set_kind()
		language "C++"
		files { "src/examples/ui_data_collections/*.cpp" }
		build_link_configuration( "eepp-ui-data-collections", true )

	project "eepp-ui-richtext"
		set_kind()
		language "C++"
		files { "src/examples/ui_richtext/*.cpp" }
		build_link_configuration( "eepp-ui-richtext", true )

	project "eepp-ui-markdownview"
		set_kind()
		language "C++"
		includedirs { "src/thirdparty" }
		files { "src/examples/ui_markdownview/*.cpp" }
		build_link_configuration( "eepp-ui-markdownview", true )

	project "eepp-ui-html"
		set_kind()
		language "C++"
		includedirs { "src/thirdparty" }
		files { "src/examples/ui_html/*.cpp" }
		build_link_configuration( "eepp-ui-html", true )

	project "eepp-richtext"
		set_kind()
		language "C++"
		files { "src/examples/richtext/*.cpp" }
		build_link_configuration( "eepp-richtext", true )

	project "eepp-7guis-counter"
		set_kind()
		language "C++"
		files { "src/examples/7guis/counter/*.cpp" }
		build_link_configuration( "eepp-7guis-counter", true )

	project "eepp-7guis-temperature-converter"
		set_kind()
		language "C++"
		files { "src/examples/7guis/temperature_converter/*.cpp" }
		build_link_configuration( "eepp-7guis-temperature-converter", true )

	project "eepp-7guis-flight-booker"
		set_kind()
		language "C++"
		files { "src/examples/7guis/flight_booker/*.cpp" }
		build_link_configuration( "eepp-7guis-flight-booker", true )

	project "eepp-7guis-timer"
		set_kind()
		language "C++"
		files { "src/examples/7guis/timer/*.cpp" }
		build_link_configuration( "eepp-7guis-timer", true )

	project "eepp-7guis-crud"
		set_kind()
		language "C++"
		files { "src/examples/7guis/crud/*.cpp" }
		build_link_configuration( "eepp-7guis-crud", true )

	project "eepp-7guis-circle-drawer"
		set_kind()
		language "C++"
		files { "src/examples/7guis/circle_drawer/*.cpp" }
		build_link_configuration( "eepp-7guis-circle-drawer", true )

	project "eepp-7guis-cells"
		set_kind()
		language "C++"
		files { "src/examples/7guis/cells/*.cpp" }
		build_link_configuration( "eepp-7guis-cells", true )

	project "eepp-ui-widget-gallery"
		set_kind()
		language "C++"
		files { "src/examples/ui_widget_gallery/*.cpp" }
		build_link_configuration( "eepp-ui-widget-gallery", true )

	project "eepp-treeviewmodel"
		set_kind()
		language "C++"
		files { "src/examples/ui_treeview_model/*.cpp" }
		build_link_configuration( "eepp-treeviewmodel", true )

	-- Tools
	project "eepp-textureatlaseditor"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		files { "src/tools/textureatlaseditor/*.cpp" }
		build_link_configuration( "eepp-TextureAtlasEditor", true )

	project "eepp-mapeditor"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		files { "src/tools/mapeditor/*.cpp" }
		eepp_module_maps_add()
		build_link_configuration( "eepp-MapEditor", true )

	project "eepp-uieditor"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty" }
		efsw_link()
		links { "pugixml-static" }
		if not os.is_real("windows") and not os.is_real("haiku") then
			links { "pthread" }
		end
		if os.is_real("macosx") then
			links { "CoreFoundation.framework", "CoreServices.framework" }
		end
		files { "src/tools/uieditor/*.cpp" }
		build_link_configuration( "eepp-UIEditor", true )

	project "ecode"
		set_kind()
		language "C++"
		files { "src/tools/ecode/**.cpp" }
		eepp_module_backward_add( true )
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty", "src/modules/languages-syntax-highlighting/src" }
		efsw_link()
		links { "languages-syntax-highlighting-static", "libyaml-static", "tinyexpr-static" }
		eepp_module_eterm_add()
		if os.is("windows") then
			links { "gumbo-parser-static" }
		end
		if not os.is("windows") and not os.is("haiku") then
			links { "pthread" }
		end
		if os.is("macosx") then
			links { "CoreFoundation.framework", "CoreServices.framework", "Cocoa.framework" }
		end
		if os.is_real("linux") or os.is_real("bsd") then
			-- libutil provides openpty(3) on Linux and FreeBSD.
			links { "util" }
		end
		if os.is("haiku") then
			links { "bsd", "network" }
		end
		if os.is("windows") and not is_vs() then
			link_windows_icon("ecode")
			if mingw_sdk_toolchain ~= "llvm-mingw-ucrt" then
				buildoptions{ "-Wa,-mbig-obj" }
			end
			linkoptions { "-Wl,--export-all-symbols" }
		end
		build_link_configuration( "ecode", false )
		configuration { "release", "windows" }
			if not is_vs() then
				buildoptions { "-g1" }
			end
		configuration { "release" }
			if os.is_real("linux") or os.is_real("macosx") or os.is_real("bsd") or os.is_real("haiku") then
				buildoptions { "-g1", "-fvisibility=default" }
			end

	if os.is("windows") then
		project "eterm-session"
			kind "ConsoleApp"
			language "C++"
			files { "src/tools/eterm-session/main.cpp", "src/tools/eterm/harnesssessionrecovery.cpp",
				"src/tools/eterm/codexsessionrelay.cpp", "src/tools/eterm/codexinvocation.cpp" }
			includedirs { "src/thirdparty" }
			build_link_configuration( "eterm-session", false, false )
	end

	project "eterm"
		set_kind()
		eepp_module_globalshortcuts_add()
		if os.is("windows") then
			-- Premake 4 derives build dependencies from project links and excludes executables
			-- from the linker input list.
			links { "eterm-session" }
		end
		language "C++"
		eepp_module_backward_add( false )
		files { "src/tools/eterm/**.cpp" }
		efsw_link()
		eepp_module_eterm_add()
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty" }
		if os.is_real("linux") or os.is_real("bsd") then
			-- libutil provides openpty(3) on Linux and FreeBSD.
			links { "util" }
		end
		if not os.is("windows") and not os.is("haiku") then
			links { "pthread" }
		end
		if os.is("macosx") then
			links { "CoreFoundation.framework", "CoreServices.framework" }
		end
		if os.is("haiku") then
			links { "bsd" }
		end
		if os.is("windows") and not is_vs() then
			link_windows_icon("eterm")
		end
		build_link_configuration( "eterm", false )

	project "eepp-texturepacker"
		kind "ConsoleApp"
		language "C++"
		eepp_module_backward_add( false )
		includedirs { "src/thirdparty" }
		files { "src/tools/texturepacker/*.cpp" }
		build_link_configuration( "eepp-TexturePacker", true )

	project "eeiv"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		files { "src/tools/eeiv/*.cpp" }
		if os.is("windows") and not is_vs() then
			link_windows_icon("eeiv")
		end
		build_link_configuration( "eeiv", false )

	project "eefm"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		includedirs { "src/thirdparty", "src/modules/languages-syntax-highlighting/src" }
		files { "src/tools/eefm/*.cpp" }
		if linux_or_bsd then
			eepp_module_dbus_headers()
			eepp_module_dbus_link()
		end
		if os.is("windows") and not is_vs() then
			link_windows_icon("eefm")
		end
		if os.is("macosx") then
			files { "src/tools/eefm/*.mm" }
			links { "Cocoa.framework" }
		end
		links { "languages-syntax-highlighting-static" }
		eepp_module_eterm_add()
		eepp_module_vfs_add()
		if os.is_real("linux") or os.is_real("bsd") then
			-- The terminal panel uses openpty(3), provided by libutil.
			links { "util" }
		end
		if os.is("haiku") then
			links { "bsd" }
		end
		if os.is_real("windows") or os.is_real("mingw32") or os.is_real("mingw64") then
			links { "shell32" } -- Recycle Bin (SHFileOperationW)
		end
		build_link_configuration( "eefm", false )

	if systemaudio_enabled then
		project "eemix"
			set_kind()
			language "C++"
			if os.is("windows") and not is_vs() then
				link_windows_icon("eemix")
			end
			files { "src/tools/eemix/*.cpp", "src/tools/guipreferences.cpp" }
			add_systemaudio()
			eepp_module_systray_add()
			eepp_module_globalshortcuts_add()
			build_link_configuration( "eemix", false )

		if linux_or_bsd then
			project "eepp-systemaudio-integration"
				kind "ConsoleApp"
				language "C++"
				targetdir(build_output .. "bin/unit_tests")
				files { "src/tests/systemaudio/*.cpp" }
				add_systemaudio()
				build_link_configuration( "eepp-systemaudio-integration", true, false )
		end
	end

	if clipboard_enabled and table.contains(backends, "SDL3") then
		project "eeclip"
			set_kind()
			language "C++"
			if os.is("windows") and not is_vs() then
				link_windows_icon("eeclip")
			end
			files { "src/tools/eeclip/*.cpp", "src/tools/guipreferences.cpp" }
			includedirs { "src/thirdparty" }
			eepp_module_clipboard_add()
			eepp_module_systray_add()
			eepp_module_globalshortcuts_add()
			build_link_configuration( "eeclip", false )
	end

	project "eproc"
		set_kind()
		language "C++"
		eepp_module_backward_add( false )
		includedirs { "src/thirdparty/efsw/include", "src/thirdparty" }
		if os.is("windows") and not is_vs() then
			link_windows_icon("eproc")
		end
		files {
			"src/tools/eproc/appconfig.cpp",
			"src/tools/eproc/eproc.cpp",
			"src/tools/eproc/guiwindowtracker.cpp",
			"src/tools/eproc/processactions.cpp",
			"src/tools/eproc/processinfo.cpp",
			"src/tools/eproc/processmodel.cpp",
			"src/tools/eproc/processtablestate.cpp",
			"src/tools/eproc/settingspanel.cpp",
			"src/tools/eproc/windowicon.cpp",
		}
		eepp_module_system_metrics_add()
		if os.is_real("linux") or os.is("bsd") then
			files { "src/tools/eproc/platform/posix/processiconresolver.cpp" }
		end
		if os.is("macosx") then
			files { "src/tools/eproc/platform/macos/processiconresolvermacos.cpp",
				"src/tools/eproc/guiwindowtrackermacos.mm" }
			links { "CoreGraphics.framework", "ImageIO.framework", "Cocoa.framework" }
		end
		build_link_configuration( "eproc", false )

	-- Tests
	project "eepp-test"
		set_kind()
		language "C++"
		files { "src/tests/test_all/*.cpp" }
		eepp_module_maps_add()
		eepp_module_physics_add()
		build_link_configuration( "eepp-test", true )

	project "eepp-ui-perf-test"
		set_kind()
		language "C++"
		files { "src/tests/ui_perf_test/*.cpp" }
		includedirs { "src/thirdparty" }
		build_link_configuration( "eepp-ui-perf-test", true )

	project "eepp-benchmarks"
		kind "ConsoleApp"
		targetdir(build_output .. "bin/benchmarks")
		language "C++"
		files { "src/benchmarks/*.cpp" }
		includedirs { "src/thirdparty" }
		eepp_module_vfs_add()
		-- UTEST_MAIN supplies a native main instead of eepp's SDL_main.
		build_link_configuration( "eepp-benchmarks", true, false )

	-- File-streamed VT processing benchmark; Ghostty's comparison tools require POSIX too.
	if os.is_real("macosx") or os.is_real("linux") then
	project "eterm-vtbench"
		kind "ConsoleApp"
		targetdir(build_output .. "bin/benchmarks")
		language "C++"
		files { "src/benchmarks/vtbench/main.cpp" }
		eepp_module_eterm_add()
		build_link_configuration( "eterm-vtbench", true, false )
	end

	project "eepp-unit_tests"
		kind "ConsoleApp"
		targetdir(build_output .. "bin/unit_tests")
		defines { "EE_UNIT_TESTS" }
		if systemaudio_enabled then
			add_systemaudio()
			includedirs { systemaudio_src }
			files { "src/tests/unit_tests/systemaudio/*.cpp", "src/tools/eemix/mixercontroller.cpp" }
		end
		files { "src/tools/uieditor/filewatcher.cpp" }
		eepp_module_globalshortcuts_add()
		includedirs { "src/modules/globalshortcuts/src" }
		files { "src/tests/unit_tests/globalshortcuts/*.cpp" }
		eepp_module_systray_add()
		includedirs { "src/modules/systray/src" }
		files { "src/tests/unit_tests/systray/*.cpp" }
		if clipboard_enabled then
			includedirs { "src/modules/clipboard/include" }
			files { "src/tests/unit_tests/eeclip/*.cpp", "src/tools/eeclip/autostart.cpp", "src/tools/eeclip/history.cpp",
					"src/tools/eeclip/historymodel.cpp", "src/tools/eeclip/historystore.cpp" }
		end
		if os.is("windows") then
			-- Native drag-and-drop regression tests call OLE directly and reference COM GUIDs.
			links { "ole32", "uuid" }
		end
		if os.is("windows") and table.contains(backends, "SDL2") then
			defines { "EE_SDL_VERSION_2" }
		end
		if os.is("macosx") and table.contains(backends, "SDL2") then
			-- Native macOS tests call SDL directly; other platforms use the normal backend links.
			defines { "EE_SDL_VERSION_2" }
			if is_xcode() or _OPTIONS["use-frameworks"] then
				links { get_backend_link_name( "SDL2" ) }
			else
				linkoptions { ( popen("sdl2-config --libs"):gsub("\n", "") ) }
			end
		elseif os.is("macosx") and table.contains(backends, "SDL3") then
			defines { "EE_SDL_VERSION_3" }
			if not is_xcode() and not _OPTIONS["use-frameworks"] then
				buildoptions { ( popen("pkg-config --cflags sdl3"):gsub("\n", "") ) }
				-- Only -L and -l: the macOS configuration already adds the rpath of SDL3, and
				-- some sdl3.pc files (Homebrew's) repeat it in --libs, which makes ld warn.
				linkoptions { ( popen("pkg-config --libs-only-L --libs-only-l sdl3"):gsub("\n", "") ) }
			else
				links { get_backend_link_name( "SDL3" ) }
			end
		end
		links { "languages-syntax-highlighting-static" }
		eepp_module_eterm_add()
		includedirs { "src/thirdparty", "src/modules/vfs/src/" }
		if vfs_sftp_enabled() then
			includedirs { "src/thirdparty/libssh2/include" }
		end
		-- Exercise the actual libpng decoder, including its platform SIMD paths. A library eepp
		-- exports isn't linked again: AddressSanitizer reports its duplicated globals. macOS
		-- exports libpng and zlib, ELF systems zlib, and eepp.dll neither.
		if not os.is("macosx") then
			links { "libpng-static" }
		end
		if os.is("windows") then
			links { "zlib-static" }
		end
		language "C++"
		if os.is("linux") then
			files { "src/tools/eefm/devicemonitor_linux.cpp" }
		end
		if not os.is("windows") and not os.is("haiku") then
			links { "pthread" }
		end
		if os.is("haiku") then
			links { "bsd", "network" }
		end
		if os.is("macosx") then
			links { "CoreGraphics.framework", "ImageIO.framework" }
			files { "src/tools/eproc/platform/macos/processiconresolvermacos.cpp" }
		end
		if os.is("windows") then
			files { "src/tools/eproc/guiwindowtracker.cpp" }
		end
		if os.is_real("bsd") then
			-- libutil provides openpty(3) on FreeBSD.
			links { "util" }
		end
		files { "src/tests/unit_tests/*.cpp",
				"src/tools/eefm/location.cpp",
				"src/tools/eproc/processinfo.cpp",
				"src/tools/eproc/processmodel.cpp",
				"src/tools/eproc/processtablestate.cpp",
				"src/tools/eproc/windowicon.cpp",
				"src/tools/ecode/ignorematcher.cpp",
				"src/tools/ecode/jsonhelper.cpp",
				"src/tools/ecode/projectdirectorytree.cpp",
				"src/tools/ecode/plugins/git/git.cpp",
				"src/tools/ecode/plugins/git/gitdiff.cpp",
				"src/tools/ecode/plugins/autocomplete/snippetparser.cpp",
				"src/tools/ecode/plugins/autocomplete/usersnippetstore.cpp",
				"src/tools/ecode/plugins/aiassistant/llmshellpolicy.cpp",
				"src/tools/ecode/plugins/aiassistant/llmapi.cpp",
				"src/tools/ecode/plugins/aiassistant/llmcompaction.cpp",
				"src/tools/ecode/plugins/aiassistant/llmtoolprotocol.cpp",
				"src/tools/ecode/plugins/aiassistant/localmodeldiscovery.cpp" }
		if os.is("macosx") then
			files { "src/tests/unit_tests/accessibility_macos_tests.mm",
					"src/tests/unit_tests/uiapplication_macos_tests.mm" }
			links { "Cocoa.framework" }
		end
		eepp_module_vfs_add()
		efsw_link()
		eepp_module_backward_add( false )
		eepp_module_system_metrics_add()
		includedirs { "src/modules/system-metrics/src" }

		build_link_configuration( "eepp-unit_tests", true )
		-- The tests are a fifth of the compile time and their own speed doesn't matter: what they
		-- measure and exercise is eepp, which keeps its release optimization.
		configuration "release"
			if not is_vs() and not os.is_real("emscripten") then
				buildoptions { "-O1" }
			end
		configuration {}

	if os.is("windows") then
		project "eepp-windows-accessibility-tests"
			kind "ConsoleApp"
			targetdir(build_output .. "bin/unit_tests")
			language "C++"
			-- Provider tests call private UIA code that the eepp DLL doesn't export.
			files { "src/tests/windows_accessibility/*.cpp",
				"src/eepp/ui/accessibility/accessibilitybackenduia.cpp",
				"src/eepp/ui/accessibility/accessibilitybackenduiaprovider.cpp",
				"src/eepp/ui/accessibility/accessibilitybackenduiatext.cpp" }
			links { "uiautomationcore", "ole32", "oleaut32", "comctl32" }
			-- This harness supplies its own native wmain instead of eepp's SDL_main.
			build_link_configuration( "eepp-windows-accessibility-tests", true, false )
			-- MinGW: the harness uses wmain, and CLSID_CUIAutomation lives in libuuid.
			configuration "gmake"
				links { "uuid" }
				linkoptions { "-municode" }
			configuration {}
	end

-- Self-contained target instruments the vendored NanoSVG fork without reusing production archives.
if _OPTIONS["with-security-fuzz"] then
	project "eepp-fuzz-nanosvg"
		kind "ConsoleApp"
		language "C++"
		configuration {}
		targetdir(build_output .. "bin/security")
		targetname "eepp-fuzz-nanosvg"
		objdir(build_output .. "obj/security-fuzz/nanosvg")
		includedirs { "src/thirdparty" }
		files { "src/tests/security/fuzz_nanosvg.cpp" }
		buildoptions { "-g", "-O1", "-fno-omit-frame-pointer",
			"-fsanitize=fuzzer,address,undefined", "-fno-sanitize-recover=all" }
		linkoptions { "-fsanitize=fuzzer,address,undefined" }
end

if os.isfile("external_projects.lua") then
	dofile("external_projects.lua")
end

if os.isfile("external_projects_premake4.lua") then
	dofile("external_projects_premake4.lua")
end
