# Boost.Multiprecision for reckon's numbers, with Boost.Math for the
# special functions at that precision and Boost.Config, which both need.
# All three are header-only and fetched at configure time, so nothing
# is installed or shipped with the app.
include(FetchContent)

set(RECKON_BOOST_TAG boost-1.87.0)
set(RECKON_BOOST_HASH_config e3e2639f5d8a6f6bac80f9883596d75a60038d4f0c9fc8c9507dcddf4d7427e4)
set(RECKON_BOOST_HASH_multiprecision 459f1d9c3f0fcaa288d3328ee55e0ada5235cd04104cf7ac7955b60e31cb0221)
set(RECKON_BOOST_HASH_math 33bc8bebff5e0f929397b84b52afbe9d0202d7b4ca68dc6516b08acba5edf023)

add_library(reckon_boost INTERFACE)
foreach(part config multiprecision math)
    FetchContent_Declare(boost_${part}
        URL https://github.com/boostorg/${part}/archive/refs/tags/${RECKON_BOOST_TAG}.tar.gz
        URL_HASH SHA256=${RECKON_BOOST_HASH_${part}}
        DOWNLOAD_EXTRACT_TIMESTAMP ON
        # Only the headers: a directory without a CMakeLists.txt, so
        # nothing of Boost's own build is added.
        SOURCE_SUBDIR headers-only)
    FetchContent_MakeAvailable(boost_${part})
    target_include_directories(reckon_boost SYSTEM INTERFACE ${boost_${part}_SOURCE_DIR}/include)
endforeach()
target_compile_definitions(reckon_boost INTERFACE BOOST_MP_STANDALONE BOOST_MATH_STANDALONE)
