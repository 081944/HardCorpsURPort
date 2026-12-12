// Minimal HLSL-only driver for the unmodified hedge-dev/XenosRecomp translator.
#include "translator_pch.h"
#include "shader_recompiler.h"
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
  if(argc!=4) return 2;
  try {
    std::ifstream in(argv[1],std::ios::binary), common(argv[2],std::ios::binary);
    if(!in || !common) return 2;
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),{});
    std::string include((std::istreambuf_iterator<char>(common)),{});
    if(data.size()<16) return 2;
    ShaderRecompiler recompiler;
    recompiler.recompile(data.data(),include);
    std::ofstream out(argv[3],std::ios::binary);
    out.write(recompiler.out.data(),recompiler.out.size());
    return out?0:2;
  } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
