# 把 src/ 与 assets/ 里的前端文件生成为 C++ 字节数组。
# 用法：
#   cmake -DOUT=... -DSRC_DIR=... -DASSETS_DIR=... -P tools/gen_assets.cmake

if(NOT OUT OR NOT SRC_DIR)
  message(FATAL_ERROR "gen_assets.cmake: 需要 -DOUT=... -DSRC_DIR=...")
endif()

file(GLOB src_files "${SRC_DIR}/*")
if(ASSETS_DIR)
  file(GLOB asset_files "${ASSETS_DIR}/*.png")
else()
  set(asset_files "")
endif()

set(content "// 由 tools/gen_assets.cmake 生成，请勿手改。\n")
string(APPEND content "#include \"app/linux/assets_data.h\"\n\n")

set(entries "")
set(index 0)

foreach(file ${src_files} ${asset_files})
  if(IS_DIRECTORY "${file}")
    continue()
  endif()

  get_filename_component(name "${file}" NAME)
  string(TOLOWER "${name}" lower)

  if(lower MATCHES "\\.html$")
    set(mime "text/html; charset=utf-8")
  elseif(lower MATCHES "\\.css$")
    set(mime "text/css; charset=utf-8")
  elseif(lower MATCHES "\\.js$")
    set(mime "application/javascript; charset=utf-8")
  elseif(lower MATCHES "\\.png$")
    set(mime "image/png")
  elseif(lower MATCHES "\\.svg$")
    set(mime "image/svg+xml")
  elseif(lower MATCHES "\\.ico$")
    set(mime "image/x-icon")
  else()
    set(mime "application/octet-stream")
  endif()

  file(READ "${file}" hex HEX)
  if(hex STREQUAL "")
    string(APPEND content "static const unsigned char kAsset${index}[] = {0};\n")
    set(size 0)
  else()
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(APPEND content "static const unsigned char kAsset${index}[] = {${bytes}};\n")
    string(LENGTH "${hex}" hex_length)
    math(EXPR size "${hex_length} / 2")
  endif()

  string(APPEND entries "    {\"${name}\", kAsset${index}, ${size}, \"${mime}\"},\n")
  math(EXPR index "${index} + 1")
endforeach()

string(APPEND content "\nnamespace voxel::assets_data {\n\n")
string(APPEND content "const Asset kAssets[] = {\n${entries}};\n\n")
string(APPEND content "const std::size_t kAssetCount = sizeof(kAssets) / sizeof(kAssets[0]);\n\n")
string(APPEND content "}  // namespace voxel::assets_data\n")

file(WRITE "${OUT}" "${content}")
