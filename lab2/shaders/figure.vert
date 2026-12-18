#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=0) out vec3 worldPos;
layout(location=1) out vec3 worldNormal;

// Один UBO объединяет камеру, модель и параметры источника света
layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix;
    vec4 eye,ambient,dirRay,dirColorIntensity,albedo,specularGloss;
} data;

void main(){
    // Из локальных координат переходим в мировые координаты
    vec4 world=data.transform*vec4(position,1);
    worldPos=world.xyz;
    worldNormal=mat3(data.normalMatrix)*normal;

    gl_Position=data.viewProjection*world;
}
