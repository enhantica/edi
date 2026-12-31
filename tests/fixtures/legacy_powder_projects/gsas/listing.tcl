source $::env(EXPGUI_READEXP)
expload [lindex $argv 0]
set expgui(debug) 0
mapexp
puts "phase|name|group|a|b|c|alpha|beta|gamma|cellFree"
foreach phase $expmap(phaselist) {
    set values [list $phase]
    foreach field {name spacegroup a b c alpha beta gamma cellref} {
        lappend values [phaseinfo $phase $field]
    }
    puts [join $values |]
}
puts "phase|atom|label|type|x|y|z|occupancy|Uiso|xyzFree|uFree|occFree"
foreach phase $expmap(phaselist) {
    foreach atom $expmap(atomlist_$phase) {
        set values [list $phase $atom]
        foreach field {label type x y z frac Uiso xref uref fref} {
            lappend values [atominfo $phase $atom $field]
        }
        puts [join $values |]
    }
}
puts "atom constraints: [constrinfo atom get 1]"
puts "wavelengths: [histinfo 1 lam1] [histinfo 1 lam2]"
puts "zero (centidegrees): [histinfo 1 zero]"
