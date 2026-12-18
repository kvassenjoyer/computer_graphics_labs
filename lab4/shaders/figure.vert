#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=0) out vec3 worldPos;
layout(location=1) out vec3 worldNormal;
layout(location=2) out vec2 texCoord;

// Общий динамический UBO модели, совпадает со структурой C++
layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix,lightViewProjection;
    vec4 eye,ambient,dirRay,dirColorIntensity,specularGloss,surface,shadowParams;
} data;
void main(){
    vec4 world=data.transform*vec4(position,1);
    worldPos=world.xyz;
    worldNormal=mat3(data.normalMatrix)*normal;
    texCoord=uv;
    // В основном проходе проецируем модель с точки зрения камеры
    gl_Position=data.viewProjection*world;
}
