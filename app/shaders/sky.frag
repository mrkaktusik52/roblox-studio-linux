#version 330 core
in vec2 ndc;
uniform mat4 inverseVP;
uniform vec3 camera;
uniform vec3 sun;
uniform bool ground;
uniform bool showGrid;
uniform float daylight;
out vec4 pixel;
float hash(vec2 p){
    vec3 p3=fract(vec3(p.xyx)*.1031);
    p3+=dot(p3,p3.yzx+33.33);
    return fract((p3.x+p3.y)*p3.z);
}
float noise(vec2 p){
    vec2 k=floor(p),f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(k),hash(k+vec2(1,0)),f.x),mix(hash(k+vec2(0,1)),hash(k+1.),f.x),f.y);
}
void main() {
    vec4 h=inverseVP*vec4(ndc,.5,1.);
    vec3 ray=normalize(h.xyz/h.w-camera);
    vec3 horizon=vec3(.835,.91,.951);
    vec3 sky=mix(horizon,vec3(.23,.56,.885),pow(max(ray.y,0.),.5));
    float sunspot=max(0.,dot(ray,sun));
    sky+=vec3(.28,.22,.13)*pow(sunspot,22.)+vec3(.85)*smoothstep(.9994,.99967,sunspot);
    if(ray.y>.01){
        vec2 p=ray.xz/(ray.y+.035)*1.25;
        float cloud=noise(p)*.56+noise(p*2.15)*.29+noise(p*4.3)*.10+noise(p*9.)*.05;
        sky=mix(sky,vec3(1.,.992,.98),.82*smoothstep(.525,.73,cloud)*smoothstep(.02,.17,ray.y));
    }
    sky=mix(vec3(.08,.13,.22),sky,daylight);
    if(ground && showGrid && ray.y*camera.y<0.) {
        vec2 plane=(camera.xz-ray.xz*(camera.y/ray.y))/4.;
        vec2 g=abs(fract(plane+.5)-.5)/max(fwidth(plane),vec2(.000001));
        float grid=1.-smoothstep(0.,1.,min(g.x,g.y));
        sky=mix(sky,vec3(.55,.65,.73),grid*.8*smoothstep(.03,.24,abs(ray.y)));
    }
    pixel=vec4(sky,1.);
}
