// Template implementation for rpc_util.h. Do not include directly.
#pragma once

#include <fstream>
#include <vector>

namespace dfs {

template <typename Writer>
bool SendFile(Writer* writer, const FileMetaInfo& meta, const std::string& path, uint32_t chunk_bytes,
              Status* local_error) {
  *local_error = Status::Ok();
  FileChunk first;
  ToProto(meta, first.mutable_meta());
  if (!writer->Write(first)) return false;

  std::ifstream in(path, std::ios::binary);
  if (!in) {
    *local_error = Status(Code::kInternal, "cannot open " + path);
    return false;
  }
  std::vector<char> buf(chunk_bytes);
  uint64_t sent = 0;
  FileChunk chunk;  // reused: bounded memory regardless of file size
  while (sent < meta.size) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    std::streamsize n = in.gcount();
    if (n <= 0) {
      *local_error = Status(Code::kInternal, "file shrank while sending: " + path);
      return false;
    }
    chunk.mutable_data()->assign(buf.data(), static_cast<size_t>(n));
    if (!writer->Write(chunk)) return false;
    sent += static_cast<uint64_t>(n);
  }
  return true;
}

}  // namespace dfs
