#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;

// Один uniform-буфер с матрицами объекта
layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 mvp;
    mat4 normalMatrix;
} objectData;
layout(location=0) out vec3 surfaceNormal;

void main(){
    gl_Position=objectData.mvp*vec4(position,1.0);
    
    surfaceNormal=mat3(objectData.normalMatrix)*normal;
}
