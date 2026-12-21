#version 330 core
out vec2 ndc;
void main(){
    vec2 pos=vec2((gl_VertexID<<1)&2,gl_VertexID&2)*2.-1.;
    ndc=pos;
    gl_Position=vec4(pos,1.,1.);
}
