// Lê a câmera do PipeWire, como qualquer outro programa.
#include "../camera_feed.hpp"

#include <utility>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 360;

} // namespace

struct CameraFeed::Impl {
    Show show;
    GstElement* pipeline = nullptr;

    void receive(GstAppSink* sink) const {
        GstSample* sample = gst_app_sink_pull_sample(sink);
        if (sample == nullptr) return;
        GstBuffer* buffer = gst_sample_get_buffer(sample);
        GstMapInfo map;
        if (gst_buffer_map(buffer, &map, GST_MAP_READ) != 0) {
            show(QImage(map.data, kWidth, kHeight, qsizetype{kWidth} * 3, QImage::Format_RGB888)
                     .copy());
            gst_buffer_unmap(buffer, &map);
        }
        gst_sample_unref(sample);
    }
};

std::unique_ptr<CameraFeed> CameraFeed::open(const QString& node, Show show) {
    gst_init(nullptr, nullptr);
    GstElement* pipeline =
        gst_parse_launch("pipewiresrc name=camera ! videoconvert ! videoscale "
                         "! video/x-raw,format=RGB,width=640,height=360 "
                         "! appsink name=saida max-buffers=1 drop=true sync=false",
                         nullptr);
    if (pipeline == nullptr) return nullptr;
    GstElement* source = gst_bin_get_by_name(GST_BIN(pipeline), "camera");
    g_object_set(source, "target-object", node.toUtf8().constData(), nullptr);
    gst_object_unref(source);
    // O relógio do PipeWire para junto com a câmera e congelaria a prévia quando ela voltasse.
    gst_pipeline_use_clock(GST_PIPELINE(pipeline), nullptr);
    auto impl = std::make_unique<Impl>(std::move(show), pipeline);
    GstElement* sink = gst_bin_get_by_name(GST_BIN(pipeline), "saida");
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = [](GstAppSink* element, gpointer self) {
        static_cast<const Impl*>(self)->receive(element);
        return GST_FLOW_OK;
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, impl.get(), nullptr);
    gst_object_unref(sink);
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    return std::unique_ptr<CameraFeed>(new CameraFeed(std::move(impl)));
}

CameraFeed::CameraFeed(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

CameraFeed::~CameraFeed() {
    gst_element_set_state(impl_->pipeline, GST_STATE_NULL);
    gst_object_unref(impl_->pipeline);
}
