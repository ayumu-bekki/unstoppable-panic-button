cmake_minimum_required(VERSION 3.16)
# Wi-Fi/BLE関連ライブラリをリンクしないよう、ビルド対象コンポーネントを最小化する
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(unstoppable-panic-button)
