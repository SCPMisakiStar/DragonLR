#version 450
// Shared Vulkan presentation effects: FXAA + independent CAS-style sharpening + colour correction.
layout(set = 2, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(set = 3, binding = 0) uniform Params {
    vec2 invResolution;
    vec2 uvScale;
    vec4 flags;
    vec4 colour;
} u;
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
void main() {
    vec2 uv = vUv * u.uvScale;
    vec4 source = texture(tex, uv);
    vec3 rgb = source.rgb;
    if (u.flags.x > 0.5) {
        vec3 nw=texture(tex,uv+vec2(-1.0,-1.0)*u.invResolution).rgb;
        vec3 ne=texture(tex,uv+vec2( 1.0,-1.0)*u.invResolution).rgb;
        vec3 sw=texture(tex,uv+vec2(-1.0, 1.0)*u.invResolution).rgb;
        vec3 se=texture(tex,uv+vec2( 1.0, 1.0)*u.invResolution).rgb;
        float m=luma(rgb), a=luma(nw), b=luma(ne), c=luma(sw), d=luma(se);
        float lo=min(m,min(min(a,b),min(c,d))), hi=max(m,max(max(a,b),max(c,d)));
        vec2 dir=vec2(-((a+b)-(c+d)),(a+c)-(b+d));
        float reduce=max((a+b+c+d)*(0.25*0.125),1.0/128.0);
        dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),vec2(-8.0),vec2(8.0))*u.invResolution;
        vec3 aa=0.5*(texture(tex,uv+dir*(1.0/3.0-0.5)).rgb+texture(tex,uv+dir*(2.0/3.0-0.5)).rgb);
        vec3 ab=aa*0.5+0.25*(texture(tex,uv-dir*0.5).rgb+texture(tex,uv+dir*0.5).rgb);
        float lb=luma(ab); rgb=(lb<lo||lb>hi)?aa:ab;
    }
    if (u.flags.y > 0.5) {
        vec3 n=texture(tex,uv+vec2(0.0,-u.invResolution.y)).rgb;
        vec3 s=texture(tex,uv+vec2(0.0, u.invResolution.y)).rgb;
        vec3 e=texture(tex,uv+vec2( u.invResolution.x,0.0)).rgb;
        vec3 w=texture(tex,uv+vec2(-u.invResolution.x,0.0)).rgb;
        vec3 lo=min(rgb,min(min(n,s),min(e,w)));
        vec3 hi=max(rgb,max(max(n,s),max(e,w)));
        float range=max(max(hi.r-lo.r,hi.g-lo.g),hi.b-lo.b);
        float amount=clamp(u.flags.z,0.0,1.0)*clamp(range*2.0,0.0,1.0)*0.25;
        rgb=clamp(rgb+(rgb-0.25*(n+s+e+w))*amount,lo,hi);
    }
    if (u.flags.w > 0.5) {
        float y=luma(rgb);
        rgb=mix(vec3(y),rgb,u.colour.x);
        rgb=(rgb-vec3(0.5))*u.colour.y+vec3(0.5+u.colour.z);
    }
    outColor=vec4(clamp(rgb,0.0,1.0),source.a);
}
