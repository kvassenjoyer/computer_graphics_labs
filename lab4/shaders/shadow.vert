#version 450
layout(location=0) in vec3 position;

layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix,lightViewProjection;
    vec4 eye,ambient,dirRay,dirColorIntensity,specularGloss,surface,shadowParams;
} data;
void main(){
    // Солнце выступает в роли камеры. Положение проецируется матрицей
    // ортографической проекции и LookAt; цвет нам не нужен
    gl_Position=data.lightViewProjection*data.transform*vec4(position,1);
}
