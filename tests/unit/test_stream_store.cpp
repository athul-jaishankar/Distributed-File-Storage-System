#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <fstream>
#include <thread>

#include "common/fsutil.h"
#include "common/hashing.h"
#include "common/key.h"
#include "common/object_store.h"
#include "common/stream.h"
#include "mini_test.h"

using namespace dfs;

namespace {

std::string TempDir() {
  char tmpl[] = "/tmp/dfs-unit-XXXXXX";
  char* d = ::mkdtemp(tmpl);
  if (!d) throw std::runtime_error("mkdtemp failed");
  return d;
}

int CountEntries(const std::string& dir) {
  int n = 0;
  if (DIR* d = ::opendir(dir.c_str())) {
    while (dirent* e = ::readdir(d)) {
      std::string s = e->d_name;
      if (s != "." && s != "..") ++n;
    }
    ::closedir(d);
  }
  return n;
}

std::string ReadAll(const std::string& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

FileMetaInfo MetaFor(const std::string& key, const std::string& data, const std::string& rv = "v1") {
  return FileMetaInfo{key, data.size(), Sha256Hex(data), rv};
}

StreamReceiver::Options Opts() {
  StreamReceiver::Options o;
  o.expected_ring_version = "v1";
  return o;
}

// Feeds `data` through a receiver in chunks of `chunk` bytes.
Status Feed(StreamReceiver* r, const std::string& data, size_t chunk) {
  for (size_t off = 0; off < data.size(); off += chunk) {
    Status s = r->OnData(data.data() + off, std::min(chunk, data.size() - off));
    if (!s.ok()) return s;
  }
  return r->Finish();
}

// Full single-node write path: receive -> temp -> commit.
Status StoreObject(ObjectStore* store, const std::string& key, const std::string& data,
                   ObjectStore::CommitResult* result = nullptr) {
  std::unique_ptr<ObjectStore::PendingWrite> pw;
  Status s = store->BeginWrite(&pw);
  if (!s.ok()) return s;
  StreamReceiver r(Opts(), [&](const char* d, size_t n) { return pw->Write(d, n); });
  FileMetaInfo meta = MetaFor(key, data);
  if (!(s = r.OnMeta(meta)).ok()) return s;
  if (!(s = store->CheckConflict(meta)).ok()) return s;
  if (!(s = Feed(&r, data, 65536)).ok()) return s;
  ObjectStore::CommitResult cr;
  s = store->Commit(pw.get(), meta, &cr);
  if (result) *result = cr;
  return s;
}

}  // namespace

// ------------------------------------------------------------ stream grammar (T11 core)

TEST(Stream, AcceptsWellFormedStreams) {
  for (size_t size : {size_t(0), size_t(1), size_t(65536), size_t(65537), size_t(300000)}) {
    std::string data(size, 'q');
    for (size_t i = 0; i < size; ++i) data[i] = static_cast<char>(i % 251);  // includes NUL bytes
    std::string sink;
    StreamReceiver r(Opts(), [&](const char* d, size_t n) { sink.append(d, n); return Status::Ok(); });
    ASSERT_OK(r.OnMeta(MetaFor("k", data)));
    ASSERT_OK(Feed(&r, data, 65536));
    EXPECT_EQ(sink, data);
  }
}

TEST(Stream, RejectsProtocolViolations) {
  const std::string data = "hello world";
  {  // data before metadata
    StreamReceiver r(Opts(), nullptr);
    EXPECT_CODE(r.OnData("x", 1), Code::kInvalidArgument);
  }
  {  // repeated metadata
    StreamReceiver r(Opts(), nullptr);
    ASSERT_OK(r.OnMeta(MetaFor("k", data)));
    EXPECT_CODE(r.OnMeta(MetaFor("k", data)), Code::kInvalidArgument);
  }
  {  // empty data chunk
    StreamReceiver r(Opts(), nullptr);
    ASSERT_OK(r.OnMeta(MetaFor("k", data)));
    EXPECT_CODE(r.OnData("", 0), Code::kInvalidArgument);
  }
  {  // oversize chunk
    std::string big(65537, 'b');
    StreamReceiver r(Opts(), nullptr);
    ASSERT_OK(r.OnMeta(MetaFor("k", big)));
    EXPECT_CODE(r.OnData(big.data(), big.size()), Code::kResourceExhausted);
  }
  {  // oversize file declared
    StreamReceiver r(Opts(), nullptr);
    FileMetaInfo m = MetaFor("k", data);
    m.size = 100ull * 1024 * 1024 + 1;
    EXPECT_CODE(r.OnMeta(m), Code::kResourceExhausted);
  }
  {  // long stream (more bytes than declared)
    StreamReceiver r(Opts(), nullptr);
    FileMetaInfo m = MetaFor("k", data);
    m.size = 5;
    ASSERT_OK(r.OnMeta(m));
    EXPECT_CODE(r.OnData(data.data(), data.size()), Code::kInvalidArgument);
  }
  {  // short stream
    StreamReceiver r(Opts(), nullptr);
    ASSERT_OK(r.OnMeta(MetaFor("k", data)));
    ASSERT_OK(r.OnData(data.data(), 3));
    EXPECT_CODE(r.Finish(), Code::kInvalidArgument);
  }
  {  // wrong checksum (well-formed hex, wrong value)
    StreamReceiver r(Opts(), nullptr);
    FileMetaInfo m = MetaFor("k", data);
    m.sha256 = Sha256Hex("other");
    ASSERT_OK(r.OnMeta(m));
    EXPECT_CODE(Feed(&r, data, 4), Code::kDataLoss);
  }
  {  // malformed checksum text
    StreamReceiver r(Opts(), nullptr);
    FileMetaInfo m = MetaFor("k", data);
    m.sha256 = "ABC";
    EXPECT_CODE(r.OnMeta(m), Code::kInvalidArgument);
  }
  {  // wrong ring version
    StreamReceiver r(Opts(), nullptr);
    EXPECT_CODE(r.OnMeta(MetaFor("k", data, "v2")), Code::kFailedPrecondition);
  }
  {  // bad key
    StreamReceiver r(Opts(), nullptr);
    EXPECT_CODE(r.OnMeta(MetaFor("../etc", data)), Code::kInvalidArgument);
  }
  {  // no metadata at all
    StreamReceiver r(Opts(), nullptr);
    EXPECT_CODE(r.Finish(), Code::kInvalidArgument);
  }
  {  // download: wrong key returned
    StreamReceiver::Options o = Opts();
    o.expected_key = "wanted";
    StreamReceiver r(o, nullptr);
    EXPECT_CODE(r.OnMeta(MetaFor("other", data)), Code::kInvalidArgument);
  }
}

TEST(Stream, SinkErrorPropagates) {
  StreamReceiver r(Opts(), [](const char*, size_t) { return ResourceExhausted("disk full"); });
  ASSERT_OK(r.OnMeta(MetaFor("k", "abc")));
  EXPECT_CODE(r.OnData("abc", 3), Code::kResourceExhausted);
}

// ------------------------------------------------------------ object store

TEST(Store, WriteThenLookupAndVerify) {
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  std::string data = std::string("bin\0ary", 7) + std::string(70000, 'z');
  ObjectStore::CommitResult cr;
  ASSERT_OK(StoreObject(&store, "reports/report.pdf", data, &cr));
  EXPECT_TRUE(cr == ObjectStore::CommitResult::kCreated);

  FileMetaInfo m;
  std::string path;
  ASSERT_OK(store.Lookup("reports/report.pdf", &m, &path));
  EXPECT_EQ(m.size, uint64_t(data.size()));
  EXPECT_EQ(m.sha256, Sha256Hex(data));
  EXPECT_EQ(ReadAll(path), data);
  EXPECT_EQ(path, root + "/objects/" + KeyDigest("reports/report.pdf") + "/data.bin");
  ASSERT_OK(store.Verify("reports/report.pdf", &m));
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);  // nothing left behind
  EXPECT_CODE(store.Lookup("absent", &m, &path), Code::kNotFound);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, EmptyFileSupported) {
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  ASSERT_OK(StoreObject(&store, "empty", ""));
  FileMetaInfo m;
  ASSERT_OK(store.Verify("empty", &m));
  EXPECT_EQ(m.size, uint64_t(0));
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, IdempotentSameContentConflictOnDifferent) {  // T10 core
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  ObjectStore::CommitResult cr;
  ASSERT_OK(StoreObject(&store, "k", "version-1", &cr));
  ASSERT_OK(StoreObject(&store, "k", "version-1", &cr));
  EXPECT_TRUE(cr == ObjectStore::CommitResult::kAlreadyIdentical);
  EXPECT_CODE(StoreObject(&store, "k", "version-2"), Code::kAlreadyExists);
  FileMetaInfo m;
  std::string path;
  ASSERT_OK(store.Lookup("k", &m, &path));
  EXPECT_EQ(ReadAll(path), std::string("version-1"));  // original untouched
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, CommitDetectsConflictEvenWithoutPrecheck) {
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  ASSERT_OK(StoreObject(&store, "k", "one"));
  std::unique_ptr<ObjectStore::PendingWrite> pw;
  ASSERT_OK(store.BeginWrite(&pw));
  ASSERT_OK(pw->Write("two", 3));
  ObjectStore::CommitResult cr;
  EXPECT_CODE(store.Commit(pw.get(), MetaFor("k", "two"), &cr), Code::kAlreadyExists);
  pw.reset();
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, CorruptionDetectedAndRepairedByVerifiedRewrite) {  // T08 core
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  ASSERT_OK(StoreObject(&store, "k", "precious bytes"));
  {
    std::fstream f(store.ObjectDir("k") + "/data.bin", std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(0);
    f.put('X');
  }
  FileMetaInfo m;
  EXPECT_CODE(store.Verify("k", &m), Code::kDataLoss);
  ObjectStore::CommitResult cr;
  ASSERT_OK(StoreObject(&store, "k", "precious bytes", &cr));
  EXPECT_TRUE(cr == ObjectStore::CommitResult::kRepaired);
  ASSERT_OK(store.Verify("k", &m));
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, AbandonedWriteIsInvisibleAndCleanedAtStartup) {  // T09 core
  std::string root = TempDir();
  {
    ObjectStore store(root, Limits{});
    ASSERT_OK(store.Init());
    std::unique_ptr<ObjectStore::PendingWrite> pw;
    ASSERT_OK(store.BeginWrite(&pw));
    ASSERT_OK(pw->Write("partial", 7));
    // Simulate a crash: leak the temp dir by copying it aside.
    std::string leaked = root + "/tmp/crashed-transfer";
    ASSERT_TRUE(::mkdir(leaked.c_str(), 0750) == 0);
    ASSERT_OK(fsutil::WriteFileDurable(leaked + "/data.bin", "partial"));
    FileMetaInfo m;
    EXPECT_CODE(store.Lookup("k", &m, nullptr), Code::kNotFound);
  }  // pw destroyed without commit -> its tmp dir removed
  EXPECT_EQ(CountEntries(root + "/tmp"), 1);
  ObjectStore restarted(root, Limits{});
  int cleaned = 0;
  ASSERT_OK(restarted.Init(&cleaned));
  EXPECT_EQ(cleaned, 1);
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, MetadataKeyMismatchIsDataLoss) {
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  ASSERT_OK(StoreObject(&store, "k", "abc"));
  std::string meta_path = store.ObjectDir("k") + "/metadata.json";
  ::unlink(meta_path.c_str());
  ASSERT_OK(fsutil::WriteFileDurable(meta_path, SerializeMeta(MetaFor("other", "abc"))));
  FileMetaInfo m;
  EXPECT_CODE(store.Lookup("k", &m, nullptr), Code::kDataLoss);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Store, ConcurrentDistinctAndSameKeyWrites) {  // T12 core
  std::string root = TempDir();
  ObjectStore store(root, Limits{});
  ASSERT_OK(store.Init());
  std::vector<std::thread> threads;
  std::atomic<int> ok{0}, conflicts{0}, other{0};
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&, i] {
      std::string data(100000 + i, static_cast<char>('a' + i));
      Status s = StoreObject(&store, "distinct/" + std::to_string(i), data);
      if (s.ok()) ok++; else other++;
    });
  }
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&, i] {
      std::string data(50000, static_cast<char>('A' + i));  // different content per writer
      Status s = StoreObject(&store, "same", data);
      if (s.ok()) ok++;
      else if (s.code() == Code::kAlreadyExists) conflicts++;
      else other++;
    });
  }
  for (auto& t : threads) t.join();
  EXPECT_EQ(ok.load(), 9);         // 8 distinct + exactly one same-key winner
  EXPECT_EQ(conflicts.load(), 7);
  EXPECT_EQ(other.load(), 0);
  FileMetaInfo m;
  ASSERT_OK(store.Verify("same", &m));  // not mixed: digest matches one writer exactly
  for (int i = 0; i < 8; ++i) ASSERT_OK(store.Verify("distinct/" + std::to_string(i), &m));
  EXPECT_EQ(CountEntries(root + "/tmp"), 0);
  fsutil::RemoveTreeQuiet(root);
}

TEST(Fs, PublishFileRespectsForce) {
  std::string root = TempDir();
  std::string out = root + "/out.bin";
  ASSERT_OK(fsutil::WriteFileDurable(root + "/t1", "first"));
  ASSERT_OK(fsutil::PublishFile(root + "/t1", out, false));
  ASSERT_OK(fsutil::WriteFileDurable(root + "/t2", "second"));
  EXPECT_CODE(fsutil::PublishFile(root + "/t2", out, false), Code::kAlreadyExists);
  EXPECT_EQ(ReadAll(out), std::string("first"));
  ASSERT_OK(fsutil::PublishFile(root + "/t2", out, true));
  EXPECT_EQ(ReadAll(out), std::string("second"));
  fsutil::RemoveTreeQuiet(root);
}
