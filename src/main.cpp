#include <nadi/nadi.h>
#include <nadicpp/interface.hpp>
#include <nadicpp/pool.hpp>
#include <nlohmann/json.hpp>
#include <time.h>
#include <pybind11/embed.h>
#include <pybind11/pybind11.h>
#include <pybind11/functional.h>
#include <pybind11_json/pybind11_json.hpp>
#include <string>

namespace py = pybind11;
using namespace py::literals;
using json = nlohmann::json;



extern "C" inline void free_simple_msg_c(nadi_message* message);

using allocator_t = nadicpp::message_allocator<free_simple_msg_c,10*1024>;

extern "C" inline void free_simple_msg_c(nadi_message* message){
    allocator_t* alloc = static_cast<allocator_t*>(message->user);
    alloc->free(message);
}


class memory_management{
    allocator_t allocator_;

    public:
    nadicpp::message allocate_json_message(nadicpp::address a, const nlohmann::json& json){
        nadicpp::message m = allocator_.allocate();
        auto pm = m.get();
        const auto json_str = json.dump();
        pm->data_length = json_str.size();
        std::copy(json_str.begin(),json_str.end(),static_cast<char*>(pm->data));
        pm->meta_hash = 0;
        pm->meta = R"({"format":"json"})";
        m.set_address(a);
        return m;
    }
};


class python_wrapper_t{
    nadicpp::callback out_;
    memory_management mgmnt_;
    py::scoped_interpreter interpreter_;
    py::module_ module_; 
    py::object json_callback = py::none(); 


    void callback(const json& data) {}
    void expose_api() {
        py::module_ nadi = module_.def_submodule("nadi", "C++ host interface");

        nadi.def("callback",
                [this](const json& data) { this->callback(data); },
                py::keep_alive<1, 0>(),  
                "Send nadi messages upstream");
    }

    nadi_status load_python_module(std::string script_path){
        try {
            py::module_ sys = py::module_::import("sys");
            py::list path = sys.attr("path");

            std::string dir = std::filesystem::path(script_path).parent_path().string();
            path.append(dir);

            std::string module_name = std::filesystem::path(script_path).stem().string();

            module_ = py::module_::import(module_name.c_str());
            return NADI_OK;
        }
        catch (const py::error_already_set& e) {
            return NADI_OK;
        }
    }
    nadi_status handle_configure(nadi_message* message){
        return NADI_OK;
    }
    public:
    python_wrapper_t(nadicpp::callback cb, std::string_view init):out_(cb){
        auto jini = json::parse(init);
        if(jini.contains("script_path") && jini["script_path"].is_string()){
            load_python_module(jini["script_path"]);
        }
        else{
            throw "missing script path";
        }
    }
    nadi_status send(nadicpp::message msg, unsigned channel){
        try {
            json meta = msg.meta();
            json data = *msg.to_json();
            module_.attr("nadi_send")(meta,data,channel);
        }
        catch (const py::error_already_set&) {

        }
        return NADI_OK;
    }
    nadi_status handle_events(){
        try {
            module_.attr("nadi_handle_events")();
        }
        catch (const py::error_already_set&) {

        }
        return NADI_OK;
    }

    static std::string descriptor(){
        using namespace nlohmann;
        json j;
        j["name"] = "nadi-signal-generator";
        auto inputs = json::array();
        inputs[0] = json::object();
        inputs[0]["channel"] = 0xF200;
        inputs[0]["name"] = "configure";
        inputs[0]["formats"] = {"json"};
        j["inputs"] = inputs;
        auto outputs = json::array();
        outputs[0] = json::object();
        outputs[0]["channel"] = 1;
        outputs[0]["name"] = "generator_output";
        outputs[0]["formats"] = {"float-nanoseconds"};
        j["outputs"] = outputs;
        return j.dump();
    }
};



NADI_WRAP_C_LIBRARY_INTERFACE(python_wrapper_t)