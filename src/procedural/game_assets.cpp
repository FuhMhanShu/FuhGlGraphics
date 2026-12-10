#include "fuhglgraphics/procedural/game_assets.hpp"
#include <fuhglgraphics/math/deterministic.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <random>
#include <utility>

namespace fuhglgraphics::procedural {
namespace {
using fuhgl::math::Vec3;
using fuhgl::render::MeshData;
namespace dm = fuhglgraphics::math::dmath;

bool fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}
bool inRange(float value, float minimum, float maximum) {
    return std::isfinite(value) && value >= minimum && value <= maximum;
}
bool validEra(Era era) {
    return era == Era::Antique || era == Era::Medieval || era == Era::Modern;
}

/// Keep the graphics palette local to these standalone assets; never change
/// existing worldgen era/material rules or their golden hashes.
struct Palette { Vec3 floor, wall, trim, wood, metal; };
Palette palette(Era era) {
    switch (era) {
    case Era::Antique: return {{.60f,.51f,.37f},{.78f,.69f,.52f},{.88f,.79f,.61f},{.48f,.29f,.13f},{.46f,.34f,.13f}};
    case Era::Medieval: return {{.34f,.31f,.29f},{.48f,.43f,.36f},{.58f,.52f,.42f},{.42f,.25f,.12f},{.23f,.25f,.26f}};
    default: return {{.43f,.47f,.49f},{.59f,.64f,.66f},{.30f,.40f,.47f},{.62f,.42f,.22f},{.41f,.49f,.55f}};
    }
}

void appendBox(MeshData& mesh, Vec3 center, Vec3 half, Vec3 color) {
    auto part = fuhgl::render::shapes::boxData(half, color);
    const auto offset = static_cast<unsigned>(mesh.vertexCount());
    for (std::size_t i = 0; i < part.vertices.size(); i += MeshData::kFloatsPerVertex) {
        part.vertices[i] += center.x;
        part.vertices[i+1] += center.y;
        part.vertices[i+2] += center.z;
    }
    mesh.vertices.insert(mesh.vertices.end(), part.vertices.begin(), part.vertices.end());
    for (auto index : part.indices) mesh.indices.push_back(offset + index);
}

AssetBounds boundsOf(std::initializer_list<const MeshData*> meshes) {
    AssetBounds result;
    bool first = true;
    for (auto* mesh : meshes) for (std::size_t i=0; i<mesh->vertices.size(); i+=MeshData::kFloatsPerVertex) {
        const Vec3 v{mesh->vertices[i],mesh->vertices[i+1],mesh->vertices[i+2]};
        if (first) { result={v,v}; first=false; }
        else {
            auto& lo=result.minimum; auto& hi=result.maximum;
            lo={std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};
            hi={std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};
        }
    }
    return result;
}

struct Cell { int x,z; };
constexpr std::array<Cell,4> neighbors{{{1,0},{-1,0},{0,1},{0,-1}}};
Vec3 centerOf(const DungeonParams& params, Cell c) {
    const float pitch=params.roomSize+params.corridorLength;
    return {(c.x-(params.gridWidth-1)*0.5f)*pitch,0,(c.z-(params.gridDepth-1)*0.5f)*pitch};
}
bool validDungeonParams(const DungeonParams& p) {
    return validEra(p.era) && p.gridWidth>=1 && p.gridWidth<=24 && p.gridDepth>=1 && p.gridDepth<=24 &&
        p.roomCount>=1 && p.roomCount<=128 && p.roomCount<=p.gridWidth*p.gridDepth &&
        p.extraConnections>=0 && p.extraConnections<=256 && inRange(p.roomSize,3,40) &&
        inRange(p.corridorLength,1,20) && inRange(p.wallHeight,2,12) &&
        inRange(p.wallThickness,.08f,.75f) && p.corridorLength>p.wallThickness &&
        inRange(p.portalWidth,.8f,p.roomSize-4*p.wallThickness) &&
        inRange(p.portalHeight,1.8f,p.wallHeight-.1f);
}

void connect(DungeonData& d, const DungeonParams& p, unsigned a, unsigned b) {
    auto& first=d.rooms[a]; auto& second=d.rooms[b];
    const Vec3 delta=second.center-first.center;
    const Vec3 direction=delta/(p.roomSize+p.corridorLength);
    const unsigned id=static_cast<unsigned>(d.portals.size());
    d.portals.push_back({id,a,b,first.center+direction*(p.roomSize*.5f),
        second.center-direction*(p.roomSize*.5f),p.portalWidth,p.portalHeight});
    first.portals.push_back(id); second.portals.push_back(id);
}

/// Build one wall at the given centerline. Segment end coordinate is room
/// half-size; an open edge has two jambs and a lintel, never a solid door.
void roomWall(DungeonData& d, const DungeonParams& p, const Palette& col,
              Vec3 center, Cell side, bool open) {
    const float half=p.roomSize*.5f, t=p.wallThickness*.5f;
    const Vec3 outward{static_cast<float>(side.x),0,static_cast<float>(side.z)};
    const Vec3 tangent{static_cast<float>(side.z),0,static_cast<float>(side.x)};
    const Vec3 origin=center+outward*half;
    auto segment=[&](float start,float end,float bottom,float top,Vec3 color){
        const float span=(end-start)*.5f;
        const Vec3 at=origin+tangent*((start+end)*.5f)+Vec3{0,(bottom+top)*.5f,0};
        const Vec3 extent=side.x ? Vec3{t,(top-bottom)*.5f,span} : Vec3{span,(top-bottom)*.5f,t};
        appendBox(d.walls,at,extent,color);
    };
    // Two perpendicular walls meet at corners; just one axis extends to
    // the outer corner to avoid coincident end faces along the wall length.
    const float reach=side.x ? half+t : half-t;
    if (!open) { segment(-reach,reach,0,p.wallHeight,col.wall); return; }
    const float opening=p.portalWidth*.5f;
    segment(-reach,-opening,0,p.wallHeight,col.wall);
    segment(opening,reach,0,p.wallHeight,col.wall);
    segment(-opening,opening,p.portalHeight,p.wallHeight,col.trim);
}

void assemble(DungeonData& d,const DungeonParams& p) {
    const auto col=palette(p.era);
    const float half=p.roomSize*.5f,t=p.wallThickness*.5f;
    for (const auto& room:d.rooms) {
        appendBox(d.floors,room.center+Vec3{0,-t,0},{half+t,t,half+t},col.floor);
        if(p.ceilings) appendBox(d.ceilings,room.center+Vec3{0,p.wallHeight+t,0},{half+t,t,half+t},col.trim);
        for(Cell side:neighbors) {
            bool open=false;
            for(unsigned id:room.portals) {
                const auto& portal=d.portals[id];
                const auto& other=d.rooms[portal.roomA==room.id?portal.roomB:portal.roomA];
                if(other.gridX-room.gridX==side.x && other.gridZ-room.gridZ==side.z) open=true;
            }
            roomWall(d,p,col,room.center,side,open);
        }
        d.sockets.push_back({"room/"+std::to_string(room.id)+"/center",room.center,{0,0,1}});
    }
    for (const auto& portal:d.portals) {
        const Vec3 center=(portal.openingA+portal.openingB)*.5f;
        const bool alongX=d.rooms[portal.roomA].gridX!=d.rooms[portal.roomB].gridX;
        // Room floors/walls extend to their outer faces. Corridor spans
        // exactly the gap between them, touching at a shared seam.
        const float length=p.corridorLength*.5f-t;
        const float width=p.portalWidth*.5f;
        auto dims=[&](float along,float vertical,float across){
            return alongX?Vec3{along,vertical,across}:Vec3{across,vertical,along};
        };
        appendBox(d.floors,center+Vec3{0,-t,0},dims(length,t,width+2*t),col.floor);
        if(p.ceilings) appendBox(d.ceilings,center+Vec3{0,p.wallHeight+t,0},dims(length,t,width+2*t),col.trim);
        for(float sign:{-1.f,1.f}) {
            const Vec3 offset=alongX?Vec3{0,p.wallHeight*.5f,sign*(width+t)}:Vec3{sign*(width+t),p.wallHeight*.5f,0};
            appendBox(d.walls,center+offset,dims(length,p.wallHeight*.5f,t),col.wall);
        }
        d.sockets.push_back({"portal/"+std::to_string(portal.id)+"/a",portal.openingA,
            (portal.openingB-portal.openingA)/p.corridorLength});
        d.sockets.push_back({"portal/"+std::to_string(portal.id)+"/b",portal.openingB,
            (portal.openingA-portal.openingB)/p.corridorLength});
    }
    d.sockets.push_back({"entrance",d.rooms[d.entrance].center,{0,0,1}});
    d.sockets.push_back({"exit",d.rooms[d.exit].center,{0,0,1}});
    d.bounds=boundsOf({&d.floors,&d.walls,&d.ceilings});
}

// FNV-1a on explicit integer bytes: independent of padding and endianness.
void hashWord(std::uint64_t& hash, unsigned word) {
    for(unsigned shift=0;shift<32;shift+=8) { hash^=(word>>shift)&0xffu; hash*=1099511628211ull; }
}
std::uint64_t topologyHash(const DungeonData& d,const DungeonParams& p) {
    std::uint64_t h=14695981039346656037ull;
    for(auto word:{kGameAssetGeneratorVersion,static_cast<unsigned>(p.gridWidth),static_cast<unsigned>(p.gridDepth),
        static_cast<unsigned>(d.rooms.size()),static_cast<unsigned>(d.portals.size()),d.entrance,d.exit}) hashWord(h,word);
    for(const auto& r:d.rooms) { hashWord(h,r.id);hashWord(h,static_cast<unsigned>(r.gridX));hashWord(h,static_cast<unsigned>(r.gridZ)); }
    for(const auto& e:d.portals) { hashWord(h,e.roomA);hashWord(h,e.roomB); }
    return h;
}

/// Indexed ring-to-ring profile for curved props, with outward normals derived
/// from the profile slope. End disks are separate flat-normal rings. The
/// profile is (height,radius), strictly ascending, radii positive.
void lathe(MeshData& mesh,const std::vector<std::pair<float,float>>& profile,int segments,Vec3 color) {
    auto vertex=[&](Vec3 p,Vec3 n,float u,float v){
        const auto id=static_cast<unsigned>(mesh.vertexCount());
        mesh.vertices.insert(mesh.vertices.end(),{p.x,p.y,p.z,n.x,n.y,n.z,color.x,color.y,color.z,u,v});
        return id;
    };
    for(std::size_t row=1;row<profile.size();++row) {
        const auto [y0,r0]=profile[row-1];const auto [y1,r1]=profile[row];
        const float slope=(r1-r0)/(y1-y0);
        const auto base=static_cast<unsigned>(mesh.vertexCount());
        for(int i=0;i<=segments;++i) {
            const float u=static_cast<float>(i)/segments;
            const float angle=dm::kTwoPi*u,x=dm::cos(angle),z=dm::sin(angle);
            const Vec3 n=fuhgl::math::normalize(Vec3{x,-slope,z});
            vertex({r0*x,y0,r0*z},n,u,0); vertex({r1*x,y1,r1*z},n,u,1);
        }
        for(int i=0;i<segments;++i) {
            const auto v=base+2u*static_cast<unsigned>(i);
            mesh.indices.insert(mesh.indices.end(),{v,v+1,v+2,v+1,v+3,v+2});
        }
    }
    for(bool top:{false,true}) {
        const auto [y,r]=top?profile.back():profile.front();
        Vec3 n{0,top?1.f:-1.f,0};const auto center=vertex({0,y,0},n,.5f,.5f);
        const auto base=static_cast<unsigned>(mesh.vertexCount());
        for(int i=0;i<segments;++i) {
            const float a=dm::kTwoPi*static_cast<float>(i)/segments;
            const float x=dm::cos(a),z=dm::sin(a);
            vertex({r*x,y,r*z},n,.5f+.5f*x,.5f+.5f*z);
        }
        for(int i=0;i<segments;++i) {
            const auto a=base+static_cast<unsigned>(i), b=base+static_cast<unsigned>((i+1)%segments);
            if(top) mesh.indices.insert(mesh.indices.end(),{center,b,a});
            else mesh.indices.insert(mesh.indices.end(),{center,a,b});
        }
    }
}
} // namespace

bool generateDungeon(const DungeonParams& p,DungeonData& out,std::string* error) {
    if(!validDungeonParams(p)) return fail(error,"Invalid dungeon dimensions, portal, era or room budget");
    DungeonData d;
    std::mt19937 rng(p.seed);
    std::vector<int> occupied(static_cast<std::size_t>(p.gridWidth*p.gridDepth),-1);
    auto index=[&](Cell c){return static_cast<std::size_t>(c.x+c.z*p.gridWidth);};
    auto inside=[&](Cell c){return c.x>=0&&c.x<p.gridWidth&&c.z>=0&&c.z<p.gridDepth;};
    auto addRoom=[&](Cell c){
        const auto id=static_cast<unsigned>(d.rooms.size());
        occupied[index(c)]=static_cast<int>(id);
        d.rooms.push_back({id,c.x,c.z,centerOf(p,c),{}});
        return id;
    };
    addRoom({p.gridWidth/2,p.gridDepth/2});
    // Seeded connected frontier growth: each newly occupied cell receives
    // one parent edge. No retries, recursion or unbounded rejection loops.
    while(static_cast<int>(d.rooms.size())<p.roomCount) {
        std::vector<std::pair<unsigned,Cell>> frontier;
        for(const auto& room:d.rooms) for(Cell offset:neighbors) {
            Cell candidate{room.gridX+offset.x,room.gridZ+offset.z};
            if(inside(candidate)&&occupied[index(candidate)]<0) frontier.push_back({room.id,candidate});
        }
        if(frontier.empty()) return fail(error,"No room placement remains");
        const auto [parent,cell]=frontier[rng()%frontier.size()];
        const auto child=addRoom(cell);
        connect(d,p,parent,child);
    }
    // Optional loops between occupied neighbors, unique by increasing room ID.
    std::vector<std::pair<unsigned,unsigned>> candidates;
    for(const auto& room:d.rooms) for(Cell offset:neighbors) {
        const Cell c{room.gridX+offset.x,room.gridZ+offset.z};
        if(!inside(c)) continue;
        const int other=occupied[index(c)];
        if(other<=static_cast<int>(room.id)) continue;
        const bool present=std::any_of(room.portals.begin(),room.portals.end(),[&](unsigned id){
            const auto& edge=d.portals[id];return edge.roomA==static_cast<unsigned>(other)||edge.roomB==static_cast<unsigned>(other);
        });
        if(!present) candidates.emplace_back(room.id,static_cast<unsigned>(other));
    }
    for(int count=0;count<p.extraConnections&&!candidates.empty();++count) {
        const auto i=rng()%candidates.size();
        const auto [a,b]=candidates[i];connect(d,p,a,b);
        candidates[i]=candidates.back();candidates.pop_back();
    }
    std::vector<int> distance(d.rooms.size(),-1);
    std::queue<unsigned> queue;queue.push(0);distance[0]=0;
    while(!queue.empty()) {
        const auto id=queue.front();queue.pop();
        if(distance[id]>distance[d.exit])d.exit=id;
        for(unsigned edge:d.rooms[id].portals) {
            const auto& portal=d.portals[edge];const auto next=portal.roomA==id?portal.roomB:portal.roomA;
            if(distance[next]<0){distance[next]=distance[id]+1;queue.push(next);}
        }
    }
    assemble(d,p);d.topologyHash=topologyHash(d,p);
    out=std::move(d);if(error)error->clear();return true;
}

const char* eraPropKindName(EraPropKind kind) {
    switch(kind) {
    case EraPropKind::Table:return "table";
    case EraPropKind::Container:return "container";
    case EraPropKind::Light:return "light";
    case EraPropKind::Column:return "column";
    }
    return nullptr;
}

bool generateEraProp(const EraPropParams& p,EraPropData& out,std::string* error) {
    const char* kind=eraPropKindName(p.kind);
    if(!kind||!validEra(p.era)||!inRange(p.scale,.1f,10)||!inRange(p.wear,0,1)||
       p.radialSegments<8||p.radialSegments>48) return fail(error,"Invalid era prop parameters");
    EraPropData d;d.family=std::string(eraName(p.era))+"/"+kind;
    const auto col=palette(p.era);
    std::mt19937 rng(p.seed);
    const float tint=(.95f+.1f*static_cast<float>(rng()&0xffffu)/65535.f)*(1.f-.25f*p.wear);
    auto box=[&](Vec3 c,Vec3 h,Vec3 color){appendBox(d.mesh,c,h,color*tint);};
    auto turning=[&](std::initializer_list<std::pair<float,float>> rings,Vec3 color){
        lathe(d.mesh,rings,p.radialSegments,color*tint);
    };
    const bool antique=p.era==Era::Antique, medieval=p.era==Era::Medieval;
    switch(p.kind) {
    case EraPropKind::Table:
        box({0,.74f,0},{.75f,.06f,.43f},antique?col.trim:col.wood);
        if(antique) {
            turning({{0,.23f},{.08f,.23f},{.15f,.14f},{.62f,.12f},{.68f,.27f}},col.wall);
        } else {
            for(float x:{-.62f,.62f})for(float z:{-.32f,.32f})box({x,.34f,z},{.055f,.34f,.055f},medieval?col.wood:col.metal);
            if(medieval) {box({0,.19f,0},{.64f,.06f,.055f},col.wood);box({0,.65f,0},{.70f,.06f,.37f},col.wood*.84f);}
        }
        d.sockets.push_back({"surface",{0,.8f,0}});break;
    case EraPropKind::Container:
        if(antique) {
            // Amphora-like terracotta vessel, stylized sealed mouth.
            turning({{0,.12f},{.06f,.17f},{.25f,.31f},{.52f,.34f},{.72f,.22f},{.81f,.12f},{.91f,.12f},{.94f,.16f},{.98f,.16f}}, {.66f,.31f,.16f});
            for(float sign:{-1.f,1.f}) {
                box({sign*.28f,.72f,0},{.085f,.035f,.055f},col.wood);
                box({sign*.36f,.61f,0},{.035f,.12f,.055f},col.wood);
                box({sign*.30f,.50f,0},{.08f,.035f,.055f},col.wood);
            }
        } else {
            box({0,.25f,0},{.52f,.25f,.32f},medieval?col.wood:col.metal);
            box({0,.53f,0},{.54f,.045f,.34f},medieval?col.wood:col.trim);
            if(medieval)box({0,.61f,0},{.48f,.045f,.28f},col.wood);
            for(float x:{-.39f,.39f})box({x,.28f,.326f},{.045f,.28f,.016f},medieval?col.metal:col.trim);
            box({0,.34f,.349f},{.08f,.055f,.025f},col.metal*.7f);
        }
        d.sockets.push_back({"interaction",{0,.45f,.40f}});break;
    case EraPropKind::Light:
        if(antique) {
            turning({{0,.15f},{.04f,.20f},{.16f,.20f},{.23f,.12f},{.26f,.09f}}, {.68f,.34f,.16f});
            box({0,.16f,.18f},{.065f,.045f,.12f},{.68f,.34f,.16f});
            d.sockets.push_back({"light",{0,.25f,.26f}});
        } else if(medieval) {
            turning({{0,.23f},{.08f,.23f},{.11f,.07f},{1.17f,.07f},{1.23f,.12f},{1.30f,.16f}},col.metal);
            turning({{1.30f,.135f},{1.48f,.085f}},col.wood);
            d.sockets.push_back({"light",{0,1.50f,0}});
        } else {
            turning({{0,.24f},{.07f,.24f},{.10f,.04f},{1.32f,.04f},{1.36f,.07f}},col.metal);
            turning({{1.36f,.30f},{1.64f,.14f}},col.trim);
            d.sockets.push_back({"light",{0,1.35f,0}});
        }
        break;
    case EraPropKind::Column:
        if(antique) {
            turning({{0,.42f},{.12f,.42f},{.22f,.30f},{.32f,.25f},{2.65f,.20f},{2.78f,.32f},{2.9f,.38f}},col.trim);
        } else if(medieval) {
            box({0,.12f,0},{.40f,.12f,.40f},col.trim);
            box({0,1.50f,0},{.27f,1.26f,.27f},col.wall);
            box({0,2.88f,0},{.37f,.12f,.37f},col.trim);
        } else {
            box({0,1.5f,0},{.23f,1.5f,.23f},col.wall);
            for(float z:{-.20f,.20f})box({0,1.5f,z},{.28f,1.5f,.04f},col.metal);
        }
        d.sockets.push_back({"top",{0,antique?2.9f:3.f,0}});break;
    }
    for(std::size_t i=0;i<d.mesh.vertices.size();i+=MeshData::kFloatsPerVertex)
        for(unsigned axis=0;axis<3;++axis)d.mesh.vertices[i+axis]*=p.scale;
    for(auto& socket:d.sockets)socket.position=socket.position*p.scale;
    d.bounds=boundsOf({&d.mesh});
    out=std::move(d);if(error)error->clear();return true;
}

} // namespace fuhglgraphics::procedural
