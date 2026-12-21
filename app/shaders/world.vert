#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in mat4 model;
layout(location=6) in vec4 color;
layout(location=7) in vec4 properties;
uniform mat4 viewProjection;
uniform mat4 lightSpace;
out vec3 worldPos;
out vec3 unitPos;
out vec3 worldNormal;
flat out vec4 surface;
flat out vec4 flags;
out vec4 projectedShadow;
void main(){
    vec4 world = model * vec4(position,1);
    worldPos=world.xyz;
    unitPos=position;
    worldNormal=normalize(transpose(inverse(mat3(model)))*normal);
    projectedShadow=lightSpace*world;
    surface=color;
    flags=properties;
    gl_Position=viewProjection*world;
}
