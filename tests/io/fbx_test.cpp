#include "io/fbx.h"
#include "io/import.h"
#include "io/temp_file.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cumadh::Mesh;
using cumadh::Vec2;
using cumadh::Vec3;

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

std::string withText(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

// One object per mesh node, in node order, each with its node's transform baked in.
void checkSeparateObjects(const cumadh::io::SceneReadResult& result) {
    REQUIRE(result.ok());
    const auto& objects = result.scene.objects;
    REQUIRE(objects.size() == 3);
    CHECK(objects[0].name == "Quad");
    CHECK(objects[1].name == "Child");
    CHECK(objects[2].name == "Mirror");
    for (const cumadh::SceneObject& object : objects) {
        CHECK(object.visible);
        CHECK(object.mesh.base().faceCount() == 1);
    }

    const Mesh& quad = objects[0].mesh.base();
    CHECK(quad.vertexCount() == 4);
    CHECK(facePositions(quad, 0) == std::vector<Vec3>{{10, 0, 0}, {11, 0, 0}, {11, 1, 0}, {10, 1, 0}});
    REQUIRE(quad.uvs.size() == 4);
    CHECK(quad.uvs[2] == Vec2{1, 1});

    // Child is under Quad, so the parent's translation applies too. It has no UVs.
    const Mesh& child = objects[1].mesh.base();
    CHECK(child.vertexCount() == 3);
    CHECK(facePositions(child, 0) == std::vector<Vec3>{{10, 0, 0}, {12, 0, 0}, {10, 2, 0}});
    CHECK(child.uvs.empty());

    // The same geometry instanced again, mirrored: winding reversed to keep facing out.
    const Mesh& mirror = objects[2].mesh.base();
    CHECK(mirror.vertexCount() == 3);
    CHECK(facePositions(mirror, 0) == std::vector<Vec3>{{0, 1, 0}, {-1, 0, 0}, {0, 0, 0}});
}

// The objects merged into one mesh (ImportOptions::combineObjects).
void checkCombined(const cumadh::io::SceneReadResult& result, const std::string& name) {
    REQUIRE(result.ok());
    REQUIRE(result.scene.objects.size() == 1);
    CHECK(result.scene.objects[0].name == name);
    const Mesh& mesh = result.scene.objects[0].mesh.base();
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

TEST_CASE("FBX: each mesh node is an object with its transform baked in", "[io][fbx]") {
    checkSeparateObjects(cumadh::io::readFbx(kSceneFbx));
}

TEST_CASE("FBX: loads from a file", "[io][fbx]") {
    const cumadh::test::TempFile file("cumadh_fbx_load", ".fbx");
    REQUIRE(cumadh::test::writeFile(file.path(), kSceneFbx));
    checkSeparateObjects(cumadh::io::loadFbxFile(file.path()));
    // Through the import dispatch: separate by default, one mesh when combining.
    checkSeparateObjects(cumadh::io::importScene(file.path()));
    cumadh::io::ImportOptions combine;
    combine.combineObjects = true;
    checkCombined(cumadh::io::importScene(file.path(), combine), cumadh::io::objectNameForFile(file.path()));
}

TEST_CASE("FBX: nodes with the same name get unique object names", "[io][fbx]") {
    const std::string scene = withText(kSceneFbx, "\"Model::Mirror\"", "\"Model::Quad\"");
    const cumadh::io::SceneReadResult result = cumadh::io::readFbx(scene);
    REQUIRE(result.ok());
    REQUIRE(result.scene.objects.size() == 3);
    CHECK(result.scene.objects[0].name == "Quad");
    CHECK(result.scene.objects[1].name == "Child");
    CHECK(result.scene.objects[2].name == "Quad_02");
}

TEST_CASE("FBX: unreadable data and scenes without meshes are errors", "[io][fbx]") {
    const auto garbage = cumadh::io::readFbx("Kaydara FBX Binary  \x00\x1a\x00 not really");
    CHECK_FALSE(garbage.ok());
    CHECK_THAT(garbage.error, ContainsSubstring("cannot read FBX"));

    const auto empty = cumadh::io::readFbx("; FBX 7.4.0 project file\n"
                                           "FBXHeaderExtension:  {\n\tFBXVersion: 7400\n}\n");
    CHECK_THAT(empty.error, ContainsSubstring("no polygon meshes"));
    CHECK(empty.scene.objects.empty());
}

TEST_CASE("FBX: positions beyond the float range are refused", "[io][fbx]") {
    // A double; no float holds it.
    const std::string scene = withText(kSceneFbx, "\"A\",10,0,0", "\"A\",1e39,0,0");
    const auto result = cumadh::io::readFbx(scene);
    CHECK_THAT(result.error, ContainsSubstring("Quad") && ContainsSubstring("not a finite number"));
    CHECK(result.scene.objects.empty());
}
