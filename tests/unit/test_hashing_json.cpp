#include "common/hashing.h"
#include "common/json.h"
#include "mini_test.h"

using namespace dfs;

TEST(Hashing, Sha256KnownVectors) {
  EXPECT_EQ(Sha256Hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
  EXPECT_EQ(Sha256Hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

TEST(Hashing, IncrementalEqualsOneShot) {
  std::string data(200000, '\0');
  for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(i * 31 + 7);
  Sha256 h;
  for (size_t off = 0; off < data.size(); off += 65536) {
    h.Update(data.data() + off, std::min<size_t>(65536, data.size() - off));
  }
  EXPECT_EQ(h.FinalHex(), Sha256Hex(data));
}

TEST(Hashing, PlacementHashIsFirst8BytesBigEndian) {
  // sha256("abc") starts ba7816bf8f01cfea
  EXPECT_EQ(PlacementHash("abc"), 0xba7816bf8f01cfeaULL);
  // Cross-checked with tests/reference/ring_reference.py
  EXPECT_EQ(PlacementHash("node:A:0"), 0xfa7f2d5f4ea6e880ULL);
}

TEST(Hashing, ValidHex) {
  EXPECT_TRUE(IsValidSha256Hex(Sha256Hex("x")));
  EXPECT_FALSE(IsValidSha256Hex(""));
  EXPECT_FALSE(IsValidSha256Hex(std::string(63, 'a')));
  EXPECT_FALSE(IsValidSha256Hex(std::string(65, 'a')));
  EXPECT_FALSE(IsValidSha256Hex(std::string(64, 'A')));  // uppercase rejected
  EXPECT_FALSE(IsValidSha256Hex(std::string(64, 'g')));
}

TEST(Json, ParseAndSerializeRoundTrip) {
  json::Value v;
  std::string err;
  ASSERT_TRUE(json::Parse(R"({"a": [1, 2.5, true, null], "s": "x\"y\\n\u00e9", "n": {"k": 18014398509481}})", &v, &err));
  ASSERT_TRUE(v.is_object());
  EXPECT_EQ(v.get("a")->as_array().size(), size_t(4));
  EXPECT_EQ(v.get("s")->as_string(), std::string("x\"y\\n\xc3\xa9"));
  EXPECT_TRUE(v.get("n")->get("k")->is_uint());
  json::Value w;
  ASSERT_TRUE(json::Parse(json::Serialize(v), &w, &err));
  EXPECT_EQ(w.get("s")->as_string(), v.get("s")->as_string());
  EXPECT_EQ(json::Serialize(w), json::Serialize(v));
}

TEST(Json, RejectsMalformed) {
  json::Value v;
  std::string err;
  EXPECT_FALSE(json::Parse("", &v, &err));
  EXPECT_FALSE(json::Parse("{", &v, &err));
  EXPECT_FALSE(json::Parse("{\"a\":1,}", &v, &err));
  EXPECT_FALSE(json::Parse("{\"a\":1} x", &v, &err));
  EXPECT_FALSE(json::Parse("{\"a\":1,\"a\":2}", &v, &err));  // duplicate key
  EXPECT_FALSE(json::Parse("\"\\ud800\"", &v, &err));
  EXPECT_FALSE(json::Parse("\"a\nb\"", &v, &err));
}

TEST(Json, SurrogatePairDecodes) {
  json::Value v;
  std::string err;
  ASSERT_TRUE(json::Parse("\"\\ud83d\\ude00\"", &v, &err));
  EXPECT_EQ(v.as_string(), std::string("\xf0\x9f\x98\x80"));
}
