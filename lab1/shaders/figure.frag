#version 450
layout(location=0) in vec3 surfaceNormal;
layout(location=0) out vec4 pixel;

void main(){
    // Постоянный цвет; простая фиксированная яркость подчёркивает грани
    vec3 light=normalize(vec3(-0.4,0.85,0.65));
    float diffuse=max(dot(normalize(surfaceNormal),light),0.0);
    pixel=vec4(vec3(0.58,0.78,0.92)*(0.32+0.68*diffuse),1.0);
}
