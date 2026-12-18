// Однократные команды: используются при подготовке ресурсов, до цикла кадров
void App::begin_upload(){
    vkcheck(vkResetCommandBuffer(command,0));
    VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkcheck(vkBeginCommandBuffer(command,&begin));
}
void App::end_upload(){
    vkcheck(vkEndCommandBuffer(command));
    VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    vkcheck(vkQueueSubmit(graphicsQueue,1,&submit,VK_NULL_HANDLE));
    vkcheck(vkQueueWaitIdle(graphicsQueue));
}

// Копирование вершин или индексов: RAM -> staging -> VRAM
void App::upload_buffer(Buffer& target,const void* bytes,VkDeviceSize size,VkBufferUsageFlags usage){
    Buffer staging{};
    try{
        create_buffer(staging,size,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging.data,bytes,static_cast<std::size_t>(size));
        create_buffer(target,size,usage|VK_BUFFER_USAGE_TRANSFER_DST_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        begin_upload();
        VkBufferCopy region{0,0,size};
        vkCmdCopyBuffer(command,staging.handle,target.handle,1,&region);
        // Барьер: запись transfer должна завершиться до чтения вершин или индексов
        VkBufferMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=(usage&VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)?VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT:VK_ACCESS_INDEX_READ_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer=target.handle;barrier.offset=0;barrier.size=size;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
            0,0,nullptr,1,&barrier,0,nullptr);
        end_upload();
    }catch(...){clear_buffer(staging);throw;}
    clear_buffer(staging);
}

// Создание единственной текстуры из PNG, загруженного из файловой системы
void App::create_texture(){
    const auto decoded=read_image(texturePath);
    texture.width=decoded.width;texture.height=decoded.height;
    const VkDeviceSize bytes=decoded.pixels.size();
    constexpr VkFormat format=VK_FORMAT_R8G8B8A8_SRGB;

    VkImageCreateInfo ci{};ci.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType=VK_IMAGE_TYPE_2D;ci.format=format;
    ci.extent={texture.width,texture.height,1};ci.mipLevels=1;ci.arrayLayers=1;
    ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.tiling=VK_IMAGE_TILING_OPTIMAL;
    ci.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    vkcheck(vkCreateImage(device,&ci,nullptr,&texture.image));
    VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,texture.image,&req);
    VkMemoryAllocateInfo alloc{};alloc.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize=req.size;alloc.memoryTypeIndex=memory_type(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkcheck(vkAllocateMemory(device,&alloc,nullptr,&texture.memory));
    vkcheck(vkBindImageMemory(device,texture.image,texture.memory,0));

    Buffer staging{};
    try{
        // Декодированные пиксели сначала записываем в доступный CPU staging-буфер
        create_buffer(staging,bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging.data,decoded.pixels.data(),decoded.pixels.size());
        begin_upload();
        // Первый переход layout: из неопределённого состояния в назначение копирования
        VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcAccessMask=0;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=texture.image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy region{};region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.imageExtent={texture.width,texture.height,1};
        vkCmdCopyBufferToImage(command,staging.handle,texture.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
        // Второй переход layout: теперь шейдер может читать готовую текстуру
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,0,nullptr,0,nullptr,1,&barrier);
        end_upload();
    }catch(...){clear_buffer(staging);throw;}
    clear_buffer(staging);

    texture.view=view(texture.image,format,VK_IMAGE_ASPECT_COLOR_BIT);
    // Сэмплер определяет фильтрацию и обработку координат за пределами [0;1]
    VkFormatProperties props{};vkGetPhysicalDeviceFormatProperties(gpu,format,&props);
    const VkFilter filter=(props.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
    VkSamplerCreateInfo si{};si.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter=filter;si.minFilter=filter;si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod=0.f;si.maxAnisotropy=1.f;
    vkcheck(vkCreateSampler(device,&si,nullptr,&texture.sampler));
    std::cout<<"Loaded albedo.png: "<<texture.width<<"x"<<texture.height<<", RGBA, device-local image\n";
}

void App::clear_texture(){
    if(texture.sampler)vkDestroySampler(device,texture.sampler,nullptr);
    if(texture.view)vkDestroyImageView(device,texture.view,nullptr);
    if(texture.image)vkDestroyImage(device,texture.image,nullptr);
    if(texture.memory)vkFreeMemory(device,texture.memory,nullptr);
    texture={};
}
