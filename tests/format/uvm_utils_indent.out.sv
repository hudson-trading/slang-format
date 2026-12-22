class component extends uvm_component;
    `uvm_component_utils_begin(component)
        `uvm_field_int(data, UVM_ALL_ON)
        `uvm_field_string(name, UVM_DEFAULT)
    `uvm_component_utils_end
    int data;
endclass

class item extends uvm_object;
    `uvm_object_utils_begin(item)
        `uvm_field_int(id, UVM_ALL_ON)
    `uvm_object_utils_end
    `unrelated_macro(item)
endclass
