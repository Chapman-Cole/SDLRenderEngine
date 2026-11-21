struct VertexStageInput {
    uint vertexID : SV_VertexID;
};

struct VertexToFragment {
    float2 pos : float2;
    float4 sv_position : SV_Position;
};

struct FragmentStageOutput {
    float4 color;
};

struct VertexUniformData {
    float2 position;
    float2 size;
    float2 windowDims;
    float cornerRadius;
    float pad;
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

    VertexToFragment output;

    float2 tempVec = positions[vertexInput.vertexID];
    tempVec.x *= vertexUniform.size.x + 2 * vertexUniform.cornerRadius; // For text highlight the bezels out instead of in
    tempVec.y *= vertexUniform.size.y;
    output.pos = tempVec;

    tempVec.x += vertexUniform.position.x - vertexUniform.cornerRadius; // Need to make sure the actual corner is at the correct position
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

#define HIGHLIGHT_TOP_LEFT_BEZEL_OUT (1 << 0)
#define HIGHLIGHT_TOP_RIGHT_BEZEL_OUT (1 << 1)
#define HIGHLIGHT_BOTTOM_LEFT_BEZEL_OUT (1 << 2)
#define HIGHLIGHT_BOTTOM_RIGHT_BEZEL_OUT (1 << 3)
#define HIGHLIGHT_TOP_LEFT_NO_BEZEL (1 << 4)
#define HIGHLIGHT_TOP_RIGHT_NO_BEZEL (1 << 5)
#define HIGHLIGHT_BOTTOM_LEFT_NO_BEZEL (1 << 6)
#define HIGHLIGHT_BOTTOM_RIGHT_NO_BEZEL (1 << 7)

struct FragmentUniformData {
    float4 color;
    float2 position;
    float2 size;
    float cornerRadius;
    uint flags;
    float2 pad;
};

[[vk::binding(0, 3)]] // SDL3 requires fragment uniform data to be in set 3
ConstantBuffer<FragmentUniformData> fragmentUniform : register(b0, space3);

[shader("fragment")]
FragmentStageOutput fragmentMain(VertexToFragment fragPos) : SV_Target {
    float2 adjustedPos = fragPos.pos;
    adjustedPos.x -= (fragmentUniform.size.x + 2 * fragmentUniform.cornerRadius) / 2.0; // For text highlight the bezels out instead of in
    adjustedPos.y += fragmentUniform.size.y / 2.0;
    float2 adjustedBounds = 0.5 * fragmentUniform.size;

    // Input.cornerRadii.x - Top Left
    // Input.cornerRadii.y - Top Right
    // Input.cornerRadii.z - Bottom Left
    // Input.cornerRadii.w - Bottom Right

    // Top Left Corner
    if ((fragmentUniform.flags & HIGHLIGHT_TOP_LEFT_NO_BEZEL) == 0) {
        if ((fragmentUniform.flags & HIGHLIGHT_TOP_LEFT_BEZEL_OUT) == 0) {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (-adjustedBounds.x + radius);
            float adjustedY = adjustedPos.y - (adjustedBounds.y - radius);

            if (
                (adjustedPos.x < -adjustedBounds.x + radius) &&
                (adjustedPos.y > adjustedBounds.y - radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                discard;
            }
        } else {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (-adjustedBounds.x - radius);
            float adjustedY = adjustedPos.y - (adjustedBounds.y - radius);

            if (
                (adjustedPos.x < -adjustedBounds.x) &&
                (adjustedPos.y > adjustedBounds.y - radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                return FragmentStageOutput(fragmentUniform.color);
            }
        }
    }

    // Top Right Corner
    if ((fragmentUniform.flags & HIGHLIGHT_TOP_RIGHT_NO_BEZEL) == 0) {
        if ((fragmentUniform.flags & HIGHLIGHT_TOP_RIGHT_BEZEL_OUT) == 0) {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (adjustedBounds.x - radius);
            float adjustedY = adjustedPos.y - (adjustedBounds.y - radius);

            if (
                (adjustedPos.x > adjustedBounds.x - radius) &&
                (adjustedPos.y > adjustedBounds.y - radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                discard;
            }
        } else {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (adjustedBounds.x + radius);
            float adjustedY = adjustedPos.y - (adjustedBounds.y - radius);

            if (
                (adjustedPos.x > adjustedBounds.x) &&
                (adjustedPos.y > adjustedBounds.y - radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                return FragmentStageOutput(fragmentUniform.color);
            }
        }
    }

    // Bottom Left Corner
    if ((fragmentUniform.flags & HIGHLIGHT_BOTTOM_LEFT_NO_BEZEL) == 0) {
        if ((fragmentUniform.flags & HIGHLIGHT_BOTTOM_LEFT_BEZEL_OUT) == 0) {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (-adjustedBounds.x + radius);
            float adjustedY = adjustedPos.y - (-adjustedBounds.y + radius);

            if (
                (adjustedPos.x < -adjustedBounds.x + radius) &&
                (adjustedPos.y < -adjustedBounds.y + radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                discard;
            }
        } else {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (-adjustedBounds.x - radius);
            float adjustedY = adjustedPos.y - (-adjustedBounds.y + radius);

            if (
                (adjustedPos.x < -adjustedBounds.x) &&
                (adjustedPos.y < -adjustedBounds.y + radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                return FragmentStageOutput(fragmentUniform.color);
            }
        }
    }

    // Bottom Right Corner
    if ((fragmentUniform.flags & HIGHLIGHT_BOTTOM_RIGHT_NO_BEZEL) == 0) {
        if ((fragmentUniform.flags & HIGHLIGHT_BOTTOM_RIGHT_BEZEL_OUT) == 0) {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (adjustedBounds.x - radius);
            float adjustedY = adjustedPos.y - (-adjustedBounds.y + radius);

            if (
                (adjustedPos.x > adjustedBounds.x - radius) &&
                (adjustedPos.y < -adjustedBounds.y + radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                discard;
            }
        } else {
            float radius = fragmentUniform.cornerRadius;

            float adjustedX = adjustedPos.x - (adjustedBounds.x + radius);
            float adjustedY = adjustedPos.y - (-adjustedBounds.y + radius);

            if (
                (adjustedPos.x > adjustedBounds.x) &&
                (adjustedPos.y < -adjustedBounds.y + radius) &&
                (adjustedX * adjustedX + adjustedY * adjustedY > radius * radius)) {
                return FragmentStageOutput(fragmentUniform.color);
            }
        }
    }

    if (adjustedPos.x < -adjustedBounds.x || adjustedPos.x > adjustedBounds.x) {
        discard;
    }

    FragmentStageOutput output;
    output.color = fragmentUniform.color;
    return output;
}
