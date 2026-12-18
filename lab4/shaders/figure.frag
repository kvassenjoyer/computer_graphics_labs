#version 450
layout(location=0) in vec3 worldPos;
layout(location=1) in vec3 worldNormal;
layout(location=2) in vec2 texCoord;
layout(location=0) out vec4 pixel;

layout(set=0,binding=0,std140) uniform ObjectData {
    mat4 viewProjection,transform,normalMatrix,lightViewProjection;
    vec4 eye,ambient,dirRay,dirColorIntensity,specularGloss,surface,shadowParams;
} data;
layout(set=0,binding=1) uniform sampler2D albedoTexture;
// Сэмплер глубины со сравнением: результат 1 - освещено, 0 - в тени
layout(set=0,binding=2) uniform sampler2DShadow shadowMap;
vec3 safeUnit(vec3 v){return v*inversesqrt(max(dot(v,v),1e-8));}

float sunVisibility(){
    if(data.shadowParams.y<0.5)return 1.0;
    vec4 clip=data.lightViewProjection*vec4(worldPos,1.0);
    vec3 p=clip.xyz/clip.w;
    vec2 uv=p.xy*0.5+0.5;
    // За границами ортографической проекции считаем поверхность освещённой
    if(any(lessThan(uv,vec2(0)))||any(greaterThan(uv,vec2(1)))||p.z<0.0||p.z>1.0)return 1.0;
    // Depth bias немного приближает проверяемый фрагмент к свету,
    // чтобы уменьшить самозатенение из-за дискретности карты глубины
    float reference=p.z-data.shadowParams.x;
    // Аппаратное сравнение LESS: reference < сохранённой глубины
    return texture(shadowMap,vec3(uv,reference));
}

void main(){
    // Октаэдр использует единственную PNG-текстуру, пол - постоянный цвет
    vec3 albedo=data.surface.a>0.5?texture(albedoTexture,texCoord).rgb:data.surface.rgb;
    vec3 N=safeUnit(worldNormal);
    vec3 V=safeUnit(data.eye.xyz-worldPos);
    vec3 L=safeUnit(-data.dirRay.xyz);
    float diffuse=max(dot(N,L),0.0);
    vec3 H=safeUnit(L+V);
    float specular=diffuse>0.0?pow(max(dot(N,H),0.0),data.specularGloss.a):0.0;
    // Тень влияет только на прямой свет; фоновое освещение остаётся
    float visibility=sunVisibility();
    vec3 light=albedo*data.ambient.rgb*data.ambient.a+
        visibility*data.dirColorIntensity.rgb*data.dirColorIntensity.a*
        (albedo*diffuse+data.specularGloss.rgb*specular);
    pixel=vec4(light/(vec3(1)+light),1);
}
