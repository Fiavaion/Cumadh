#include "io/fbx.h"
#include "io/temp_file.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cre::Mesh;
using cre::Vec2;
using cre::Vec3;

namespace {

// A tiny ASCII FBX 7.4 scene, Y-up, one unit per metre-less unit:
//   Quad       quad geometry with UVs, translated by (10, 0, 0)
//     Child    triangle geometry, scaled by 2, parented under Quad
//   Mirror     the same triangle geometry again (an instance), scaled by (-1, 1, 1)
constexpr const char* kSceneFbx = R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
}
GlobalSettings:  {
	Version: 1000
	Properties70:  {
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",1
	}
}
Objects:  {
	Geometry: 1000, "Geometry::QuadMesh", "Mesh" {
		Vertices: *12 {
			a: 0,0,0,1,0,0,1,1,0,0,1,0
		}
		PolygonVertexIndex: *4 {
			a: 0,1,2,-4
		}
		GeometryVersion: 124
		LayerElementUV: 0 {
			Version: 101
			Name: "map1"
			MappingInformationType: "ByPolygonVertex"
			ReferenceInformationType: "IndexToDirect"
			UV: *8 {
				a: 0,0,1,0,1,1,0,1
			}
			UVIndex: *4 {
				a: 0,1,2,3
			}
		}
		Layer: 0 {
			Version: 100
			LayerElement:  {
				Type: "LayerElementUV"
				TypedIndex: 0
			}
		}
	}
	Geometry: 1001, "Geometry::TriMesh", "Mesh" {
		Vertices: *9 {
			a: 0,0,0,1,0,0,0,1,0
		}
		PolygonVertexIndex: *3 {
			a: 0,1,-3
		}
		GeometryVersion: 124
	}
	Model: 2000, "Model::Quad", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Translation", "Lcl Translation", "", "A",10,0,0
		}
	}
	Model: 2001, "Model::Child", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Scaling", "Lcl Scaling", "", "A",2,2,2
		}
	}
	Model: 2002, "Model::Mirror", "Mesh" {
		Version: 232
		Properties70:  {
			P: "Lcl Scaling", "Lcl Scaling", "", "A",-1,1,1
		}
	}
}
Connections:  {
	C: "OO",2000,0
	C: "OO",2001,2000
	C: "OO",2002,0
	C: "OO",1000,2000
	C: "OO",1001,2001
	C: "OO",1001,2002
}
)";

std::vector<Vec3> facePositions(const Mesh& mesh, uint32_t face) {
    std::vector<Vec3> out;
    for (uint32_t vertex : mesh.faceVertices(face)) {
        out.push_back(mesh.positions[vertex]);
    }
    return out;
}

// Index of the face whose corners are exactly `positions`, in order; -1 if none.
int findFace(const Mesh& mesh, const std::vector<Vec3>& positions) {
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        if (facePositions(mesh, f) == positions) {
            return static_cast<int>(f);
        }
    }
    return -1;
}

void checkScene(const cre::io::MeshReadResult& result) {
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    CHECK(mesh.vertexCount() == 10); // 4 + 3 + 3: each instance gets its own vertices
    REQUIRE(mesh.faceCount() == 3);

    // Node transforms are baked in, including the parent's translation for Child.
    const int quad = findFace(mesh, {{10, 0, 0}, {11, 0, 0}, {11, 1, 0}, {10, 1, 0}});
    const int child = findFace(mesh, {{10, 0, 0}, {12, 0, 0}, {10, 2, 0}});
    // Mirrored by its negative scale, so the winding is reversed to keep facing out.
    const int mirror = findFace(mesh, {{0, 1, 0}, {-1, 0, 0}, {0, 0, 0}});
    REQUIRE(quad >= 0);
    CHECK(child >= 0);
    CHECK(mirror >= 0);

    // UVs per corner: the quad's from the file, the triangles' padded with (0, 0).
    REQUIRE(mesh.uvs.size() == mesh.corners.size());
    const uint32_t first = mesh.faces[static_cast<uint32_t>(quad)].firstCorner;
    CHECK(mesh.uvs[first + 0] == Vec2{0, 0});
    CHECK(mesh.uvs[first + 2] == Vec2{1, 1});
    CHECK(mesh.uvs[first + 3] == Vec2{0, 1});
    CHECK(mesh.uvs[mesh.faces[static_cast<uint32_t>(child)].firstCorner] == Vec2{0, 0});
}

} // namespace

TEST_CASE("FBX: ASCII scene merges mesh nodes with transforms baked in", "[io][fbx]") {
    checkScene(cre::io::readFbx(kSceneFbx));
}

TEST_CASE("FBX: loads from a file", "[io][fbx]") {
    const cre::test::TempFile file("cre_fbx_load", ".fbx");
    REQUIRE(cre::test::writeFile(file.path(), kSceneFbx));
    checkScene(cre::io::loadFbxFile(file.path()));
}

TEST_CASE("FBX: unreadable data and scenes without meshes are errors", "[io][fbx]") {
    const auto garbage = cre::io::readFbx("Kaydara FBX Binary  \x00\x1a\x00 not really");
    CHECK_FALSE(garbage.ok());
    CHECK_THAT(garbage.error, ContainsSubstring("cannot read FBX"));

    const auto empty = cre::io::readFbx("; FBX 7.4.0 project file\n"
                                        "FBXHeaderExtension:  {\n\tFBXVersion: 7400\n}\n");
    CHECK_THAT(empty.error, ContainsSubstring("no polygon meshes"));
    CHECK(empty.mesh.positions.empty());
}

TEST_CASE("FBX: positions beyond the float range are refused", "[io][fbx]") {
    std::string scene = kSceneFbx;
    const std::string translation = "\"A\",10,0,0";
    const std::size_t at = scene.find(translation);
    REQUIRE(at != std::string::npos);
    scene.replace(at, translation.size(), "\"A\",1e39,0,0"); // a double; no float holds it
    const auto result = cre::io::readFbx(scene);
    CHECK_THAT(result.error, ContainsSubstring("Quad") && ContainsSubstring("not a finite number"));
    CHECK(result.mesh.positions.empty());
}
