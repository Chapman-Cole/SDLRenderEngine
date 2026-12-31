struct VertexStageInput {
    uint vertexID : SV_VertexID;
};

struct VertexToFragment {
    float2 pos : POSITION;
    float2 uv : TEXCOORD;
    float4 sv_position : SV_Position;
};

struct FragmentStageOutput {
    float4 color;
};

struct VertexUniformData {
    float2 position;
    float2 size;
    float2 windowDims;
    float2 pad;
};

[[vk::binding(0, 1)]] // SDL3 requires vertex uniform data to be in set 1
ConstantBuffer<VertexUniformData> vertexUniform : register(b0, space1);

[shader("vertex")]
VertexToFragment vertexMain(VertexStageInput vertexInput) {
    // Since the rectangles are drawn from top left down, make the top left corner of the triangle (0,0)
    // so that the y doesn't have to have a negative scale that would screw up the counter-clockwise
    // winding of the rectangle and cause it to not render when backface culling is enabled (the default chosen
    // for the engine is CCW faces as front)
    static float2 positions[6] = {
        float2(0.0, 0.0),
        float2(0.0, -1.0),
        float2(1.0, 0.0),

        float2(1.0, 0.0),
        float2(0.0, -1.0),
        float2(1.0, -1.0)
    };

    // SDL3 gpu api natively treats uv texture coordinates as having top left as (0,0)
    // and icreasing downwards
    static float2 uv[6] = {
        float2(0.0, 0.0),
        float2(0.0, 1.0),
        float2(1.0, 0.0),

        float2(1.0, 0.0),
        float2(0.0, 1.0),
        float2(1.0, 1.0)
    };

    VertexToFragment output;
    output.uv = uv[vertexInput.vertexID];

    float2 tempVec = positions[vertexInput.vertexID];
    tempVec.x *= vertexUniform.size.x;
    tempVec.y *= vertexUniform.size.y;
    output.pos = tempVec;

    tempVec.x += vertexUniform.position.x;
    tempVec.y -= vertexUniform.position.y;

    float pixelScaleX = (1.0 - (-1.0)) / vertexUniform.windowDims.x;
    float pixelScaleY = (1.0 - (-1.0)) / vertexUniform.windowDims.y;

    tempVec.x *= pixelScaleX;
    tempVec.y *= pixelScaleY;

    // Translates to upper left corner
    tempVec.x -= 1;
    tempVec.y += 1;

    output.sv_position = float4(tempVec, 0.0, 1.0);

    return output;
}

[[vk::binding(0, 2)]] // SDL3 requires fragment sampler data to be in set 2
Sampler2D texture : register(t0, space2) : register(s0, space2);

[shader("fragment")]
FragmentStageOutput fragmentMain(VertexToFragment fragPos) : SV_Target {
    FragmentStageOutput output;
    output.color = texture.Sample(fragPos.uv);
    return output;
}
