// Карта теней не зависит от размеров swapchain и создаётся один раз
void App::create_shadow_resources(){
    VkImageCreateInfo ci{};ci.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType=VK_IMAGE_TYPE_2D;ci.format=shadow.format;
    ci.extent={shadowSize,shadowSize,1};ci.mipLevels=1;ci.arrayLayers=1;
    ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.tiling=VK_IMAGE_TILING_OPTIMAL;
    ci.usage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    vkcheck(vkCreateImage(device,&ci,nullptr,&shadow.image));
    VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,shadow.image,&req);
    VkMemoryAllocateInfo alloc{};alloc.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize=req.size;alloc.memoryTypeIndex=memory_type(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkcheck(vkAllocateMemory(device,&alloc,nullptr,&shadow.memory));
    vkcheck(vkBindImageMemory(device,shadow.image,shadow.memory,0));
    shadow.view=view(shadow.image,shadow.format,VK_IMAGE_ASPECT_DEPTH_BIT);
    // Сравнивающий сэмплер выдаёт видимость по сравнению reference < storedDepth
    VkSamplerCreateInfo si{};si.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.minFilter=si.magFilter=VK_FILTER_NEAREST;
    si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor=VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    si.compareEnable=VK_TRUE;si.compareOp=VK_COMPARE_OP_LESS;
    si.maxLod=0;si.maxAnisotropy=1.f;
    vkcheck(vkCreateSampler(device,&si,nullptr,&shadow.sampler));
    std::cout<<"Shadow depth map: "<<shadowSize<<"x"<<shadowSize<<"; compare sampler LESS\n";
}

// Графический конвейер Dynamic Rendering без VkRenderPass и VkFramebuffer
void App::create_shadow_pipeline(){
    struct Module {
        VkDevice device;VkShaderModule handle{};
        ~Module(){if(handle)vkDestroyShaderModule(device,handle,nullptr);}
    } module{device,shader("shadow.vert.spv")};
    // Используем только вершинный шейдер: он вычисляет глубину геометрии с точки зрения солнца
    VkPipelineShaderStageCreateInfo stage{};stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage=VK_SHADER_STAGE_VERTEX_BIT;stage.module=module.handle;stage.pName="main";
    const VkVertexInputBindingDescription binding{0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription position{0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,p)};
    VkPipelineVertexInputStateCreateInfo vi{};vi.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&binding;
    vi.vertexAttributeDescriptionCount=1;vi.pVertexAttributeDescriptions=&position;
    VkPipelineInputAssemblyStateCreateInfo ia{};ia.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{};vp.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount=1;vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{};rs.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{};ms.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{};ds.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable=VK_TRUE;ds.depthWriteEnable=VK_TRUE;ds.depthCompareOp=VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo blend{};blend.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    const VkDynamicState modes[]{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount=2;dynamic.pDynamicStates=modes;
    // Формат изображения указывается прямо в структуре динамического рендеринга
    VkPipelineRenderingCreateInfo rendering{};rendering.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount=0;rendering.depthAttachmentFormat=shadow.format;
    VkGraphicsPipelineCreateInfo ci{};ci.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext=&rendering;ci.stageCount=1;ci.pStages=&stage;
    ci.pVertexInputState=&vi;ci.pInputAssemblyState=&ia;ci.pViewportState=&vp;
    ci.pRasterizationState=&rs;ci.pMultisampleState=&ms;ci.pDepthStencilState=&ds;
    ci.pColorBlendState=&blend;ci.pDynamicState=&dynamic;ci.layout=pipelineLayout;
    ci.renderPass=VK_NULL_HANDLE;
    vkcheck(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&ci,nullptr,&shadowPipeline));
}

// Общая отрисовка двух моделей: меняются геометрия и смещение динамического UBO
void App::draw_models(){
    const VkDeviceSize offset=0;
    for(uint32_t i=0;i<modelCount;++i){
        const auto& m=meshes[i];
        vkCmdBindVertexBuffers(command,0,1,&m.vertices.handle,&offset);
        vkCmdBindIndexBuffer(command,m.indices.handle,0,VK_INDEX_TYPE_UINT32);
        const uint32_t dynamicOffset=static_cast<uint32_t>(i*uniformStride);
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,1,&objectSet,1,&dynamicOffset);
        vkCmdDrawIndexed(command,m.count,1,0,0,0);
    }
}

// Каждый кадр заново строим глубину сцены с точки зрения солнца
void App::render_shadow(){
    // Первый кадр: UNDEFINED. Следующие: карта находилась в режиме чтения шейдером
    VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout=shadowReady?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    barrier.srcAccessMask=shadowReady?VK_ACCESS_SHADER_READ_BIT:0;
    barrier.dstAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=shadow.image;barrier.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
    const VkPipelineStageFlags depthTests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    vkCmdPipelineBarrier(command,shadowReady?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        depthTests,0,0,nullptr,0,nullptr,1,&barrier);

    // При Dynamic Rendering передаём конкретный image view непосредственно в команду
    VkRenderingAttachmentInfo attachment{};attachment.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView=shadow.view;attachment.imageLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue.depthStencil={1.f,0};
    VkRenderingInfo rendering{};rendering.sType=VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea={{0,0},{shadowSize,shadowSize}};rendering.layerCount=1;
    rendering.colorAttachmentCount=0;rendering.pDepthAttachment=&attachment;
    vkCmdBeginRendering(command,&rendering);
    const VkViewport vp{0,0,float(shadowSize),float(shadowSize),0,1};
    const VkRect2D scissor{{0,0},{shadowSize,shadowSize}};
    vkCmdSetViewport(command,0,1,&vp);vkCmdSetScissor(command,0,1,&scissor);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,shadowPipeline);
    draw_models();
    vkCmdEndRendering(command);

    // Разрешаем фрагментному шейдеру читать только что построенную карту
    barrier.oldLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    barrier.newLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command,depthTests,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,0,nullptr,0,nullptr,1,&barrier);
    shadowReady=true;
}

void App::clear_shadow(){
    if(shadowPipeline)vkDestroyPipeline(device,shadowPipeline,nullptr);
    if(shadow.sampler)vkDestroySampler(device,shadow.sampler,nullptr);
    if(shadow.view)vkDestroyImageView(device,shadow.view,nullptr);
    if(shadow.image)vkDestroyImage(device,shadow.image,nullptr);
    if(shadow.memory)vkFreeMemory(device,shadow.memory,nullptr);
}
