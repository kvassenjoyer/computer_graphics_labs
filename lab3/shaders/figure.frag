#version 450
layout(location=0) in vec3 worldPos;
layout(location=1) in vec3 worldNormal;
layout(location=2) in vec2 texCoord;
layout(location=0) out vec4 pixel;

layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix;
    vec4 eye,ambient,dirRay,dirColorIntensity,specularGloss;
} data;
// Один совмещённый дескриптор изображения и сэмплера
layout(set=0,binding=1) uniform sampler2D albedoTexture;
vec3 safeUnit(vec3 v){return v*inversesqrt(max(dot(v,v),1e-8));}

// Модель Блинна-Фонга для одного направленного источника
void main(){
    // Получаем основный цвет поверхности из текстуры по интерполированным UV
    vec3 albedo=texture(albedoTexture,texCoord).rgb;
    vec3 N=safeUnit(worldNormal);
    vec3 V=safeUnit(data.eye.xyz-worldPos);
    vec3 L=safeUnit(-data.dirRay.xyz);
    // Диффузное отражение зависит от угла между нормалью и направлением на свет
    float diffuse=max(dot(N,L),0.0);
    // Полувектор между направлениями на свет и на камеру; степень задаёт узость блика
    vec3 H=safeUnit(L+V);
    float specular=diffuse>0.0?pow(max(dot(N,H),0.0),data.specularGloss.a):0.0;
    // Складываем фон, диффузное и зеркальное освещение
    vec3 light=albedo*data.ambient.rgb*data.ambient.a+
        data.dirColorIntensity.rgb*data.dirColorIntensity.a*
        (albedo*diffuse+data.specularGloss.rgb*specular);
    pixel=vec4(light/(vec3(1)+light),1);
}
