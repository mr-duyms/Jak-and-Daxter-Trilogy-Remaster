#include <cstdio>
#include <string>

#include "common/custom_data/Tfrag3Data.h"
#include "common/util/FileUtil.h"
#include "common/util/Serializer.h"
#include "common/util/compress.h"
#include "decompiler/level_extractor/fr3_to_gltf.h"

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "Usage: fr3_hfrag_export <input.fr3> <output.glb>\n");
    return 1;
  }

  const fs::path in_path = argv[1];
  const fs::path out_path = argv[2];

  auto data = file_util::read_binary_file(in_path);
  auto decomp_data = compression::decompress_zstd(data.data(), data.size());

  tfrag3::Level level;
  Serializer ser(decomp_data.data(), decomp_data.size());
  level.serialize(ser);

  std::printf("[fr3_hfrag_export] Loaded '%s': hfrag verts=%zu indices=%zu corners=%zu buckets=%zu wang_tex=%d\n",
              level.level_name.c_str(), level.hfrag.vertices.size(), level.hfrag.indices.size(),
              level.hfrag.corners.size(), level.hfrag.buckets.size(), level.hfrag.wang_tree_tex_id[0]);

  float min_y = 1e9f, max_y = -1e9f;
  for (size_t bi = 0; bi < level.hfrag.buckets.size(); bi++) {
    const auto& b = level.hfrag.buckets[bi];
    float bmin = 1e9f, bmax = -1e9f;
    for (u32 ci : b.corners) {
      const auto& c = level.hfrag.corners.at(ci);
      const u32 end_idx = std::min<u32>(c.index_start + c.index_length, static_cast<u32>(level.hfrag.indices.size()));
      for (u32 k = c.index_start; k < end_idx; k++) {
        u32 vi = level.hfrag.indices[k];
        if (vi != UINT32_MAX && vi < level.hfrag.vertices.size()) {
          float ym = level.hfrag.vertices[vi].height / 4096.f;
          bmin = std::min(bmin, ym);
          bmax = std::max(bmax, ym);
        }
      }
    }
    if (!b.corners.empty()) {
      if (bi > 0) {
        min_y = std::min(min_y, bmin);
        max_y = std::max(max_y, bmax);
      }
      std::printf("  bucket %zu: corners=%zu y=[%.2f, %.2f] m\n", bi, b.corners.size(), bmin, bmax);
    }
  }
  std::printf("  active hfrag y range (buckets >= 1): [%.2f, %.2f] m\n", min_y, max_y);

  file_util::create_dir_if_needed_for_file(out_path);
  save_level_hfrag_as_gltf(level, out_path);
  std::printf("[fr3_hfrag_export] Wrote %s\n", out_path.string().c_str());
  return 0;
}
