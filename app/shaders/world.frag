#version 330 core
in vec3 worldPos;
in vec3 unitPos;
in vec3 worldNormal;
flat in vec4 surface;
flat in vec4 flags;
in vec4 projectedShadow;
uniform vec3 camera;
uniform vec3 sun;
uniform vec3 ambient;
uniform float brightness;
uniform bool showGrid;
uniform bool useShadows;
uniform sampler2DShadow depthMap;
uniform int lightCount;
uniform vec4 lights[8];
uniform vec3 tints[8];
out vec4 pixel;

float hash(vec2 p) {
    vec3 n=fract(vec3(p.xyx)*vec3(.1231,.1157,.0973));
    n+=dot(n,n.yzx+33.33);
    return fract((n.x+n.y)*n.z);
}
float noise(vec2 p) {
    vec2 i=floor(p),u=fract(p);
    u=u*u*(3.0-2.0*u);
    return mix(mix(hash(i),hash(i+vec2(1,0)),u.x),mix(hash(i+vec2(0,1)),hash(i+1.),u.x),u.y);
}
float occlusion(vec3 n) {
    if(!useShadows)return 1.;
    vec3 q=projectedShadow.xyz/projectedShadow.w*.5+.5;
    float edge=max(abs(q.x-.5),abs(q.y-.5))*2.;
    if(edge>1.||q.z<0.||q.z>=1.)return 1.;
    q.z-=max(.00012,.00048*(1.-dot(n,sun)));
    float cover=0.;
    vec2 stepSize=1./vec2(textureSize(depthMap,0));
    for(int x=-1;x<=1;x++)for(int y=-1;y<=1;y++){
        cover+=texture(depthMap,q+vec3(vec2(x,y)*stepSize,0.));
    }
    return mix(cover/9.,1.,smoothstep(.85,1.,edge));
}
float grid(vec2 uv) {
    vec2 w=max(fwidth(uv),vec2(.0001));
    vec2 a=abs(fract(uv+.5)-.5)/w;
    return (1.-smoothstep(.05,.95,min(a.x,a.y)))*(1.-smoothstep(.18,.95,max(w.x,w.y)));
}
void main() {
    vec3 norm=normalize(worldNormal);
    vec3 viewDir=normalize(camera-worldPos);
    float dist=length(camera-worldPos);
    vec3 base=surface.rgb;
    int mat=int(flags.x+.5);
    float gloss=.025+flags.y*.4;
    vec3 ax=abs(norm);
    vec2 uv= ax.y>max(ax.x,ax.z)?worldPos.xz:(ax.x>ax.z?worldPos.zy:worldPos.xy);
    if(mat==2) { // Wood
        float streak=noise(uv*vec2(.6,9.)+4.*noise(uv*.5));
        base*=.91+.15*streak;
    } else if(mat==3) { // Brick
        vec2 st=uv*vec2(.46,1.3);
        st.x+=mod(floor(st.y),2.)*.5;
        float seam=grid(st);
        base=base*(.90+.18*hash(floor(st)))+seam*.08;
    } else if(mat==4) {
        base*=.92+.12*noise(uv*8.)+.03*noise(uv*.8);
    } else if(mat==5) {
        gloss+=.38;
        base*=.89+ax.y*.1;
    } else if(mat==6) {
        gloss+=.22;
        base=mix(base,vec3(.8,.92,1.),pow(1.-abs(dot(viewDir,norm)),3.)*.55);
    } else if(mat==7) {
        base*=.97+.045*noise(uv*13.);
    } else if(mat==8) {
        float grain=noise(uv*vec2(.22,2.4));
        base*=.95+.13*grain;
        gloss+=.2;
    }
    if(flags.z==1. && norm.y>.95 && showGrid) {
        float minor=grid(worldPos.xz/4.);
        float major=grid(worldPos.xz/16.);
        float checker=mod(floor(worldPos.x/4.)+floor(worldPos.z/4.),2.);
        base*=.96+.04*checker*(1.-smoothstep(80.,160.,dist));
        base=mix(base,vec3(.32,.37,.45),.23*minor+.26*major);
    }
    if(flags.z==2. && unitPos.y>.499) {
        vec2 q=unitPos.xz;
        float r=length(q);
        float a=atan(q.y,q.x);
        float shape=min(abs(r-.29)-.017,abs(r-.125)-.014);
        shape=min(shape,max(abs(sin(a*6.))*.09-.02,abs(r-.205)-.055));
        float w=max(.00001,fwidth(r));
        base=mix(base,vec3(.22,.26,.31),1.-smoothstep(-w,w,shape));
    }
    float lambert=max(0.,dot(norm,sun));
    float shadow=occlusion(norm);
    float hemi=.5+.5*norm.y;
    vec3 indirect=mix(vec3(.48,.43,.42),vec3(.69,.78,.91),hemi);
    indirect*=ambient;
    vec3 lit=base*(indirect+vec3(.47,.425,.36)*lambert*shadow*brightness);
    float highlight=pow(max(0.,dot(norm,normalize(sun+viewDir))),mat==5?32.:70.);
    lit+=gloss*shadow*highlight*brightness;
    for(int i=0;i<lightCount;i++){
        vec3 delta=lights[i].xyz-worldPos;
        float att=max(0.,1.-length(delta)/lights[i].w);
        lit+=base*tints[i]*att*att*max(0.,dot(normalize(delta),norm));
    }
    if(mat==1)lit=base*1.14+.09;
    if(flags.w>0.)lit=mix(lit,vec3(.12,.62,1.),.105);
    float fog=smoothstep(85.,640.,dist)*.94;
    pixel=vec4(mix(lit,vec3(.835,.91,.951),fog),surface.a);
}
