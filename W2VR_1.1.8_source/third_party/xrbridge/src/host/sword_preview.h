#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include <map>
#include <string>
#include "../../include/xrbridge/ipc.h"

class SwordPreview {
    using Vertex = float[8];
    struct Constants {
        float rotation[4], position[4], fovTangents[4], model[4];
    };
    template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Mesh {
        ComPtr<ID3D11Buffer> vertices, indices;
        ComPtr<ID3D11ShaderResourceView> diffuse;
        UINT count = 0;
        float cuttingStart = 0, cuttingEnd = 0;
    };
    std::map<std::wstring,Mesh> meshes_;
    ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depth_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    UINT depthWidth_ = 0, depthHeight_ = 0;

    static constexpr char shader_[] = R"hlsl(
cbuffer Grip : register(b0) {
    float4 rotation, position, fov, model;
};
Texture2D diffuse : register(t0);
SamplerState diffuseSampler : register(s0);
struct Varying { float4 clip : SV_Position; float3 normal : NORMAL; float2 uv : TEXCOORD0; };
float3 Rotate(float3 v) {
    float3 t = 2 * cross(rotation.xyz, v);
    return v + rotation.w * t + cross(rotation.xyz, t);
}
Varying VS(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) {
    Varying o;
    o.uv = uv;
    // Blade points along the controller's forward axis; the mesh hilt is below its origin.
    float3 v = Rotate(float3(p.x, -p.y, -p.z - model.x)) + position.xyz;
    float d = -v.z;
    o.clip = float4((2*v.x - (fov.y+fov.x)*d)/(fov.y-fov.x),
                    (2*v.y - (fov.w+fov.z)*d)/(fov.w-fov.z),
                    (d-0.035)*(20.0/(20.0-0.035)), d);
    o.normal = Rotate(float3(n.x, -n.y, -n.z));
    return o;
}
float4 PS(Varying i) : SV_Target {
    float light = 0.38 + 0.62 * saturate(abs(dot(normalize(i.normal), normalize(float3(0.4, 0.75, 0.5)))));
    float3 color = diffuse.Sample(diffuseSampler, i.uv).rgb * light;
    if (position.w > 0) color = pow(saturate(color), 1.0 / 2.2);
    return float4(color, 1);
}
)hlsl";

    static bool Load(ID3D11Device* dev, const wchar_t* path, Mesh& mesh) {
        FILE* file = nullptr;
        if (_wfopen_s(&file, path, L"rb") || !file) return false;
        uint32_t counts[5]{};
        float cut[2]{};
        if (fread(counts,sizeof(uint32_t),5,file)!=5 ||
            fread(cut,sizeof(float),2,file)!=2 ||
            !counts[0] || counts[0]>65535 || !counts[1] || counts[1]>300000 || counts[1]%3) {
            fclose(file);
            return false;
        }
        const UINT width=counts[2], height=counts[3];
        if (counts[4]!=0x33535732 || width<4 || width>4096 || height<4 || height>4096 || width%4 || height%4) {
            fclose(file);
            return false;
        }
        const UINT pitch=width/4*8;
        std::vector<float> vertices(size_t(counts[0])*8);
        std::vector<uint16_t> indices(counts[1]);
        std::vector<uint8_t> pixels(size_t(pitch)*(height/4));
        const bool complete=fread(vertices.data(),sizeof(Vertex),counts[0],file)==counts[0] &&
            fread(indices.data(),sizeof(uint16_t),counts[1],file)==counts[1] &&
            fread(pixels.data(),1,pixels.size(),file)==pixels.size();
        fclose(file);
        if (!complete || !std::isfinite(cut[0]) || !std::isfinite(cut[1])) return false;
        for (auto index:indices) if (index>=counts[0]) return false;
        for (auto value:vertices) if (!std::isfinite(value)) return false;
        auto buffer=[&](UINT size,UINT bind,const void* data,ID3D11Buffer** output) {
            D3D11_BUFFER_DESC d{};
            d.ByteWidth=size;
            d.BindFlags=bind;
            d.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA init{data,0,0};
            return SUCCEEDED(dev->CreateBuffer(&d,&init,output));
        };
        if (!buffer(counts[0]*sizeof(Vertex),D3D11_BIND_VERTEX_BUFFER,vertices.data(),mesh.vertices.GetAddressOf()) ||
            !buffer(counts[1]*sizeof(uint16_t),D3D11_BIND_INDEX_BUFFER,indices.data(),mesh.indices.GetAddressOf()))
            return false;
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width=width;
        texture.Height=height;
        texture.MipLevels=1;
        texture.ArraySize=1;
        texture.Format=DXGI_FORMAT_BC1_UNORM_SRGB;
        texture.SampleDesc.Count=1;
        texture.Usage=D3D11_USAGE_IMMUTABLE;
        texture.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA texData{pixels.data(),pitch,0};
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&texture,&texData,tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,mesh.diffuse.GetAddressOf()))) return false;
        mesh.count=counts[1];
        mesh.cuttingStart=cut[0];
        mesh.cuttingEnd=cut[1];
        return true;
    }

public:
    bool Init(ID3D11Device* dev) {
        D3D11_BUFFER_DESC constants{};
        constants.ByteWidth=sizeof(Constants);
        constants.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&constants,nullptr,constants_.GetAddressOf()))) return false;
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sampler, sampler_.GetAddressOf()))) return false;
        ComPtr<ID3DBlob> vs, ps, errors;
        auto compile = [&](const char* entry, const char* target, ID3DBlob** bytecode) {
            errors.Reset();
            if (SUCCEEDED(D3DCompile(shader_, sizeof(shader_) - 1, "sword_preview", nullptr, nullptr,
                                     entry, target, 0, 0, bytecode, errors.GetAddressOf()))) return true;
            if (errors) LOGE("Sword preview shader: %s", static_cast<const char*>(errors->GetBufferPointer()));
            return false;
        };
        if (!compile("VS", "vs_5_0", vs.GetAddressOf()) || !compile("PS", "ps_5_0", ps.GetAddressOf()) ||
            FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, vertexShader_.GetAddressOf())) ||
            FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, pixelShader_.GetAddressOf()))) return false;
        const D3D11_INPUT_ELEMENT_DESC input[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}
        };
        if (FAILED(dev->CreateInputLayout(input, 3, vs->GetBufferPointer(), vs->GetBufferSize(), layout_.GetAddressOf()))) return false;
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&raster, rasterizer_.GetAddressOf()))) return false;
        return true;
    }

    bool SetDepthSize(ID3D11Device* dev, UINT width, UINT height) {
        if (depth_ && width == depthWidth_ && height == depthHeight_) return true;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthTexture;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> view;
        D3D11_TEXTURE2D_DESC depth{};
        depth.Width = width;
        depth.Height = height;
        depth.MipLevels = depth.ArraySize = depth.SampleDesc.Count = 1;
        depth.Format = DXGI_FORMAT_D32_FLOAT;
        depth.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(dev->CreateTexture2D(&depth, nullptr, depthTexture.GetAddressOf())) ||
            FAILED(dev->CreateDepthStencilView(depthTexture.Get(), nullptr, view.GetAddressOf()))) return false;
        depth_ = view;
        depthWidth_ = width;
        depthHeight_ = height;
        return true;
    }

    void Begin(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target) {
        ctx->ClearDepthStencilView(depth_.Get(),D3D11_CLEAR_DEPTH,1.f,0);
        ctx->OMSetRenderTargets(1,&target,depth_.Get());
        ctx->OMSetBlendState(nullptr,nullptr,0xffffffff);
        ctx->OMSetDepthStencilState(nullptr,0);
        const D3D11_VIEWPORT viewport{0,0,float(depthWidth_),float(depthHeight_),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->RSSetState(rasterizer_.Get());
    }

    bool Draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, uint32_t modelId,
              const wchar_t* part, const XrPosef& pose, const XrFovf& fov, bool encodeSrgb,
              float* cuttingStart = nullptr, float* cuttingEnd = nullptr) {
        const std::wstring path=L"W2VRAssets/"+std::to_wstring(modelId)+L"_"+part+L".mesh";
        const auto [it,newModel]=meshes_.try_emplace(path);
        auto& mesh=it->second;
        if (newModel && !Load(dev,path.c_str(),mesh)) LOGW("Tracked equipment: could not load %ls",path.c_str());
        if (!mesh.count) return false;
        const auto& q=pose.orientation;
        const auto& p=pose.position;
        const float offset=cuttingEnd ? xrb::kTrackedSwordHiltOffset : 0.f;
        const Constants cb{{q.x,q.y,q.z,q.w},{p.x,p.y,p.z,encodeSrgb ? 1.f : 0.f},
                           {std::tan(fov.angleLeft),std::tan(fov.angleRight),std::tan(fov.angleDown),std::tan(fov.angleUp)},
                           {offset,0,0,0}};
        const UINT stride=sizeof(Vertex), zero=0;
        ctx->IASetInputLayout(layout_.Get());
        ctx->IASetVertexBuffers(0,1,mesh.vertices.GetAddressOf(),&stride,&zero);
        ctx->IASetIndexBuffer(mesh.indices.Get(),DXGI_FORMAT_R16_UINT,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&cb,0,0);
        ctx->VSSetShader(vertexShader_.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetShader(pixelShader_.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetShaderResources(0,1,mesh.diffuse.GetAddressOf());
        ctx->PSSetSamplers(0,1,sampler_.GetAddressOf());
        ctx->DrawIndexed(mesh.count,0,0);
        ID3D11ShaderResourceView* none=nullptr;
        ctx->PSSetShaderResources(0,1,&none);
        if (cuttingStart) *cuttingStart=mesh.cuttingStart;
        if (cuttingEnd) *cuttingEnd=mesh.cuttingEnd;
        return true;
    }
};
