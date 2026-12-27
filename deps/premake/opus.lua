opus = {
  root = path.join(dependencies.basePath, "opus"),
}

opus.source = path.join(opus.root, "src")

function opus.defines()
  defines({
    "OPUS_BUILD",

    "WIN32=1",
    "_WIN32=1",
    "WIN64=1",
    "_WIN64=1",

    -- Opus features
    "OPUS_BUILD=1",
    "FLOATING_POINT=1", -- Use floating-point API
    -- MSVC supports variable length arrays via standard workarounds in opus_types.h
    "VAR_ARRAYS=1",

    -- Runtime CPU feature detection
    "CPU_INFO_BY_C=1",
    "OPUS_HAVE_RTCD=1",

    -- Default in `x86-64` march
    "OPUS_X86_PRESUME_SSE=1",
    "OPUS_X86_PRESUME_SSE2=1",

    'PACKAGE_NAME="opus"',
    'PACKAGE_VERSION="1.5.2"',
  })
end

function opus.import()
  opus.defines()
  links({ "opus" })
  opus.includes()
end

function opus.includes()
  opus.defines()
  includedirs({
    path.join(opus.root, "include"),
    path.join(opus.root, "silk"),
    path.join(opus.root, "silk/x86"),
    path.join(opus.root, "silk/float"),
    path.join(opus.root, "silk/float/x86"),
    path.join(opus.root, "celt"),
    path.join(opus.root, "celt/x86"),

    path.join(opus.root),
  })
end

function opus.project()
  project("opus")
  language("C")

  opus.includes()

  -- Voice packets from other players are decoded by this library. Turn on the
  -- run-time checks upstream enables by default: they validate decoder state
  -- and sizes, and abort instead of continuing with corrupted memory.
  defines({ "ENABLE_HARDENING" })

  -- Detect stack buffer overwrites before a function returns. clang-cl already
  -- does this by default (/GS), clang does not.
  filter("toolset:not msc*")
  buildoptions({ "-fstack-protector-strong" })
  filter({})

  files({
    path.join(opus.source, "*.c"),
    path.join(opus.root, "silk/*.c"),
    path.join(opus.root, "silk/float/*.c"),
    path.join(opus.root, "celt/*.c"),
    path.join(opus.root, "celt/x86/*.c"),
  })

  warnings("Off")
  kind("StaticLib")
end

table.insert(dependencies, opus)
