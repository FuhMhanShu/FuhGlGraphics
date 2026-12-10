#include "test_framework.hpp"
#include <fuhglgraphics/procedural/game_assets.hpp>
#include <fuhglgraphics/scene/picking.hpp>
#include <algorithm>
#include <limits>
#include <queue>
#include <set>

using namespace fuhglgraphics::procedural;
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;
namespace {
namespace scene=fuhglgraphics::scene;

Vec3 position(const MeshData& mesh,unsigned index) {
    const auto offset=static_cast<std::size_t>(index)*MeshData::kFloatsPerVertex;
    return {mesh.vertices[offset],mesh.vertices[offset+1],mesh.vertices[offset+2]};
}
bool validMesh(const MeshData& mesh,const AssetBounds& bounds) {
    if(mesh.vertices.size()%11 || mesh.indices.size()%3)return false;
    for(float value:mesh.vertices)if(!std::isfinite(value))return false;
    for(auto index:mesh.indices)if(index>=mesh.vertexCount())return false;
    for(unsigned i=0;i<mesh.vertexCount();++i) {
        const auto v=position(mesh,i);
        if(v.x<bounds.minimum.x||v.x>bounds.maximum.x||v.y<bounds.minimum.y||v.y>bounds.maximum.y||
           v.z<bounds.minimum.z||v.z>bounds.maximum.z)return false;
    }
    return true;
}
bool hits(const MeshData& mesh,Vec3 start,Vec3 dir,float distance) {
    const scene::Ray ray{start,dir};
    for(std::size_t i=0;i<mesh.indices.size();i+=3) {
        float t,u,v;
        if(scene::rayIntersectTriangle(ray,position(mesh,mesh.indices[i]),position(mesh,mesh.indices[i+1]),
            position(mesh,mesh.indices[i+2]),t,u,v)&&t<=distance)return true;
    }
    return false;
}
void layoutChecks() {
    std::set<std::uint64_t> hashes;
    for(unsigned seed=0;seed<64;++seed) {
        DungeonParams p;p.seed=seed;p.roomCount=1+static_cast<int>(seed%36);
        p.extraConnections=5;p.era=static_cast<Era>(seed%3);p.ceilings=seed%2;
        DungeonData d,replay;
        CHECK(generateDungeon(p,d));CHECK(generateDungeon(p,replay));
        CHECK(d.topologyHash==replay.topologyHash&&d.floors.vertices==replay.floors.vertices&&d.walls.indices==replay.walls.indices);
        hashes.insert(d.topologyHash);
        CHECK(d.rooms.size()==static_cast<unsigned>(p.roomCount));
        CHECK(d.portals.size()>=d.rooms.size()-1&&d.portals.size()<=d.rooms.size()-1+5);
        CHECK(validMesh(d.floors,d.bounds)&&validMesh(d.walls,d.bounds)&&validMesh(d.ceilings,d.bounds));
        CHECK(d.ceilings.vertices.empty()==!p.ceilings);
        std::set<std::pair<int,int>> cells;
        std::set<std::pair<unsigned,unsigned>> edges;
        for(const auto& room:d.rooms) {
            CHECK(room.id<d.rooms.size()&&cells.emplace(room.gridX,room.gridZ).second);
        }
        for(const auto& edge:d.portals) {
            CHECK(edge.id<d.portals.size()&&edge.roomA<d.rooms.size()&&edge.roomB<d.rooms.size());
            const auto& a=d.rooms[edge.roomA];const auto& b=d.rooms[edge.roomB];
            CHECK(edges.emplace(std::min(edge.roomA,edge.roomB),std::max(edge.roomA,edge.roomB)).second);
            CHECK(std::abs(a.gridX-b.gridX)+std::abs(a.gridZ-b.gridZ)==1);
            CHECK(std::find(a.portals.begin(),a.portals.end(),edge.id)!=a.portals.end());
            CHECK(std::find(b.portals.begin(),b.portals.end(),edge.id)!=b.portals.end());
        }
        // Independent BFS confirms connectivity and farthest-room exit contract.
        std::vector<int> distances(d.rooms.size(),-1);std::queue<unsigned> queue;
        queue.push(d.entrance);distances[d.entrance]=0;
        while(!queue.empty()) {
            const auto id=queue.front();queue.pop();
            for(auto edgeId:d.rooms[id].portals) {
                const auto& edge=d.portals[edgeId];const auto next=edge.roomA==id?edge.roomB:edge.roomA;
                if(distances[next]<0){distances[next]=distances[id]+1;queue.push(next);}
            }
        }
        CHECK(*std::min_element(distances.begin(),distances.end())==0);
        CHECK(distances[d.exit]==*std::max_element(distances.begin(),distances.end()));
    }
    CHECK(hashes.size()>50);
    DungeonParams full;full.gridWidth=16;full.gridDepth=8;full.roomCount=128;
    DungeonData d;CHECK(generateDungeon(full,d)&&d.rooms.size()==128);
    const auto hash=d.topologyHash;
    full.roomCount=129;std::string error;CHECK(!generateDungeon(full,d,&error)&&!error.empty()&&d.topologyHash==hash);
    full.roomCount=12;full.portalWidth=full.roomSize;CHECK(!generateDungeon(full,d));
    full.portalWidth=2;full.roomSize=std::numeric_limits<float>::quiet_NaN();CHECK(!generateDungeon(full,d));
}
void geometryChecks() {
    DungeonParams p;p.gridWidth=3;p.gridDepth=3;p.roomCount=9;p.ceilings=true;
    DungeonData d;CHECK(generateDungeon(p,d));
    for(const auto& edge:d.portals) {
        const Vec3 direction=fuhgl::math::normalize(edge.openingB-edge.openingA);
        const Vec3 offset={-direction.z,0,direction.x};
        const auto& a=d.rooms[edge.roomA];const auto& b=d.rooms[edge.roomB];
        // Real ray/triangle tests prove the advertised openings are passable,
        // the adjacent jambs and lintel block, and corridor floor is present.
        for(float across:{-.8f,0.f,.8f}) {
            const Vec3 origin=a.center+Vec3{0,1,0}+offset*(across*p.portalWidth*.5f);
            CHECK(!hits(d.walls,origin,direction,fuhgl::math::length(b.center-a.center)));
        }
        CHECK(hits(d.walls,a.center+Vec3{0,1,0}+offset*(p.portalWidth*.5f+.1f),direction,p.roomSize*.5f+.2f));
        CHECK(hits(d.walls,a.center+Vec3{0,p.portalHeight+.2f,0},direction,p.roomSize*.5f+.2f));
        const Vec3 midpoint=(edge.openingA+edge.openingB)*.5f;
        CHECK(hits(d.floors,midpoint+Vec3{0,.5f,0},{0,-1,0},1.f));
        CHECK(hits(d.ceilings,midpoint+Vec3{0,p.wallHeight-.5f,0},{0,1,0},1.f));
    }
}
void eraChecks() {
    std::set<std::string> families;
    for(Era era:{Era::Antique,Era::Medieval,Era::Modern}) {
        for(EraPropKind kind:{EraPropKind::Table,EraPropKind::Container,EraPropKind::Light,EraPropKind::Column}) {
            EraPropParams p;p.era=era;p.kind=kind;
            EraPropData a,b;CHECK(generateEraProp(p,a)&&generateEraProp(p,b));
            CHECK(families.insert(a.family).second&&a.mesh.vertexCount()>0&&!a.sockets.empty());
            CHECK(validMesh(a.mesh,a.bounds)&&a.mesh.vertices==b.mesh.vertices&&a.mesh.indices==b.mesh.indices);
            CHECK_NEAR(a.bounds.minimum.y,0.f,1e-6f);
            p.scale=2;CHECK(generateEraProp(p,b));CHECK_NEAR(b.bounds.maximum.y,2*a.bounds.maximum.y,1e-5f);
            CHECK_NEAR(b.sockets.front().position.y,2*a.sockets.front().position.y,1e-5f);
            p.scale=1;p.seed++;CHECK(generateEraProp(p,b));CHECK(a.mesh.vertices!=b.mesh.vertices);
            p.scale=-1;CHECK(!generateEraProp(p,b)&&b.family==a.family);
        }
    }
    CHECK(families.size()==12);
    EraPropData output;EraPropParams p;p.era=static_cast<Era>(99);CHECK(!generateEraProp(p,output));
    p.era=Era::Modern;p.kind=static_cast<EraPropKind>(99);CHECK(!generateEraProp(p,output));
}
}
int main() {
    layoutChecks();geometryChecks();eraChecks();
    std::printf("game_assets: %d checks, %d failures\n",fuhglgraphicstest::checks(),fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures()?1:0;
}
