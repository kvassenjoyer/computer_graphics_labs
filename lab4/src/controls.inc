// Интерфейс: камера, параметры солнца, карта теней и материал
void App::ui(float dt){
    (void)dt;
    ImGui_ImplVulkan_NewFrame();ImGui_ImplGlfw_NewFrame();
    const float s=uiScale;
    ImGui::GetStyle()=uiBase;ImGui::GetStyle().ScaleAllSizes(s);
    ImGui::GetIO().FontGlobalScale=s/3.f;ImGui::NewFrame();
    const auto size=ImGui::GetIO().DisplaySize;panelWidth=panel_width(s);

    const auto vec3=[&](const char* name,Vec& a,float lo,float hi){
        float p[]{a.x,a.y,a.z};ImGui::SetNextItemWidth(-110*s);
        if(ImGui::DragFloat3(name,p,.045f,lo,hi))a={p[0],p[1],p[2]};
    };
    const auto slider=[&](const char* name,float& a,float lo,float hi){
        ImGui::SetNextItemWidth(-110*s);ImGui::SliderFloat(name,&a,lo,hi);
    };
    const auto rgb=[&](const char* name,Vec& a){
        float p[]{a.x,a.y,a.z};ImGui::SetNextItemWidth(-110*s);
        if(ImGui::ColorEdit3(name,p))a={p[0],p[1],p[2]};
    };

    ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({panelWidth,size.y});
    ImGui::Begin("Controls",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|
        ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored({.52f,.83f,.99f,1},"COMPUTER GRAPHICS / LAB 04");
    ImGui::TextWrapped("Shadow mapping | Variant 02");
    ImGui::SetNextItemWidth(-110*s);ImGui::SliderFloat("UI scale",&uiScale,1.f,3.f,"%.2fx");
    ImGui::Separator();
    ImGui::TextWrapped("Albedo: albedo.png (%u x %u)",texture.width,texture.height);
    if(ImGui::BeginTabBar("Basic controls")){
        // Настройки карты теней: включение, охват ортографической области и поправка глубины
        if(ImGui::BeginTabItem("Shadow")){
            ImGui::Checkbox("Enabled",&shadowsEnabled);
            ImGui::Text("Map: %u x %u",shadowSize,shadowSize);
            ImGui::SetNextItemWidth(-110*s);
            ImGui::SliderFloat("Coverage",&shadowHalfExtent,1.5f,9.f,"%.2f");
            ImGui::TextWrapped("Area: %.2f x %.2f = %.1f",2*shadowHalfExtent,2*shadowHalfExtent,4*shadowHalfExtent*shadowHalfExtent);
            ImGui::SetNextItemWidth(-110*s);
            ImGui::SliderFloat("Depth bias",&depthBias,0.f,.01f,"%.5f");
            if(ImGui::Button("Reset shadows")){
                shadowHalfExtent=5.f;depthBias=.0012f;shadowsEnabled=true;
            }
            ImGui::TextWrapped("Coverage is half the side of the light's orthographic projection.");
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Camera")){
            vec3("Position",camera.eye,-12,12);
            slider("Yaw",camera.yaw,-180,180);slider("Pitch",camera.pitch,-87,87);
            slider("Roll",camera.roll,-180,180);slider("Vertical FOV",camera.fov,28,90);
            if(ImGui::Button("Reset camera"))camera=Camera{};
            ImGui::EndTabItem();
        }
        // Направленный свет не имеет положения. Ambient - фоновая составляющая
        if(ImGui::BeginTabItem("Sun")){
            ImGui::Checkbox("Enabled",&dirEnabled);
            slider("Ray yaw",dirYaw,-180,180);slider("Ray pitch",dirPitch,-87,-10);
            rgb("Sun color",dirTint);slider("Intensity",dirStrength,0,6);
            ImGui::Separator();
            rgb("Ambient color",ambientTint);slider("Ambient strength",ambientStrength,0,1.2f);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Material")){
            // Альбедо загружено из файла; редактируем только свойства блика
            rgb("Specular color",material.specular);
            slider("Shininess",material.gloss,2,160);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(!canCapture);
    if(ImGui::Button("Screenshot"))captureRequest=true;
    ImGui::EndDisabled();
    if(!info.empty())ImGui::TextWrapped("%s",info.c_str());
    ImGui::End();
    ImGui::Render();
}
