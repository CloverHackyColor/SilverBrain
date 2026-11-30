# SilverBrain
This is crossplatform AI engine based on llama.cpp libraries with graphical UI. Our fork https://github.com/CloverHackyColor/llama.cpp is used, but master branch is not good, use silver-upstream-clean branch.

## Download
git clone --recurse-submodule https://github.com/CloverHackyColor/SilverBrain.git

cd third_party/llama.cpp

git checkout silver-upstream-clean

git pull
cd ../..

## To compile
* cmake --preset macos && cmake --build build 
* cmake --preset windows && cmake --build build 

## Requirements
Qt6 preferable, Qt5.15 is posiible
