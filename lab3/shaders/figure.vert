#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
// UV хранится в вершине и интерполируется растеризатором
layout(location=2) in vec2 uv;
layout(location=0) out vec3 worldPos;
layout(location=1) out vec3 worldNormal;
layout(location=2) out vec2 texCoord;

// Динамический UBO: Vulkan выбирает структуру модели при привязке дескриптора
layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix;
    vec4 eye,ambient,dirRay,dirColorIntensity,specularGloss;
} data;
void main(){
    // Из локальных координат переходим в мировые координаты
    vec4 world=data.transform*vec4(position,1);
    worldPos=world.xyz;
    worldNormal=mat3(data.normalMatrix)*normal;
    texCoord=uv;
    gl_Position=data.viewProjection*world;
}
