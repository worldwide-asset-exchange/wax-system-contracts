#include <eosio.system/eosio.system.hpp>
#include <eosio.token/eosio.token.hpp>

#include <eosio/crypto.hpp>
#include <eosio/dispatcher.hpp>

#include <cmath>

namespace eosiosystem {

   using eosio::current_time_point;
   using eosio::token;

   system_contract::system_contract( name s, name code, datastream<const char*> ds )
   :native(s,code,ds),
    _voters(get_self(), get_self().value),
    _wpsvoters(get_self(), get_self().value),
    _producers(get_self(), get_self().value),
    _producers2(get_self(), get_self().value),
    _global(get_self(), get_self().value),
    _global2(get_self(), get_self().value),
    _global3(get_self(), get_self().value),
    _global4(get_self(), get_self().value),
    _global5(get_self(), get_self().value),
    _global6(get_self(), get_self().value),
    _global7(get_self(), get_self().value),
    _global8(get_self(), get_self().value),
    _standbys(get_self(), get_self().value),
    _standby_disallow(get_self(), get_self().value),
    _rammarket(get_self(), get_self().value),
    _proposers(get_self(), get_self().value),
    _proposals(get_self(), get_self().value),
    _committees(get_self(), get_self().value),
    _reviewers(get_self(), get_self().value),
    _wps_global(get_self(), get_self().value)
   {
      _wps_state = _wps_global.exists() ? _wps_global.get() : wps_global_state{};
      _gstate  = _global.exists() ? _global.get() : get_default_parameters();
      _gstate2 = _global2.exists() ? _global2.get() : eosio_global_state2{};
      _gstate3 = _global3.exists() ? _global3.get() : eosio_global_state3{};
      _gstate4 = _global4.exists() ? _global4.get() : eosio_global_state4{};
      _gstate5 = _global5.exists() ? _global5.get() : eosio_global_state5{};
      _gstate6 = _global6.exists() ? _global6.get() : eosio_global_state6{};
      _gstate7 = _global7.exists() ? _global7.get() : eosio_global_state7{};
      _gstate8 = _global8.exists() ? _global8.get() : eosio_global_state8{};

      // Initialize binary_extension fields with defaults if they don't have values
      // This ensures tests and deployments have consistent behavior
      if( !_gstate4.active_producer_count.has_value() ) {
         _gstate4.active_producer_count = max_active_producers;
      }
      if( !_gstate4.min_cooldown_secs.has_value() ) {
         _gstate4.min_cooldown_secs = 86400;
      }
      if( !_gstate4.last_change_time.has_value() ) {
         _gstate4.last_change_time = 0;
      }
      if( !_gstate4.min_bps_voting_reward.has_value() ) {
         _gstate4.min_bps_voting_reward = 16;
      }
   }

   eosio_global_state system_contract::get_default_parameters() {
      eosio_global_state dp;
      get_blockchain_parameters(dp);
      return dp;
   }

   symbol system_contract::core_symbol()const {
      const static auto sym = get_core_symbol( _rammarket );
      return sym;
   }

   system_contract::~system_contract() {
      _wps_global.set( _wps_state, get_self() );
      _global.set( _gstate, get_self() );
      _global2.set( _gstate2, get_self() );
      _global3.set( _gstate3, get_self() );
      _global4.set( _gstate4, get_self() );
      _global5.set( _gstate5, get_self() );
      _global6.set( _gstate6, get_self() );
      _global7.set( _gstate7, get_self() );
      _global8.set( _gstate8, get_self() );
   }

   void system_contract::setram( uint64_t max_ram_size ) {
      require_auth( get_self() );

      check( _gstate.max_ram_size < max_ram_size, "ram may only be increased" ); /// decreasing ram might result market maker issues
      check( max_ram_size < 1024ll*1024*1024*1024*1024, "ram size is unrealistic" );
      check( max_ram_size > _gstate.total_ram_bytes_reserved, "attempt to set max below reserved" );

      auto delta = int64_t(max_ram_size) - int64_t(_gstate.max_ram_size);
      auto itr = _rammarket.find(ramcore_symbol.raw());

      /**
       *  Increase the amount of ram for sale based upon the change in max ram size.
       */
      _rammarket.modify( itr, same_payer, [&]( auto& m ) {
         m.base.balance.amount += delta;
      });

      _gstate.max_ram_size = max_ram_size;
   }

   void system_contract::update_ram_supply() {
      auto cbt = eosio::current_block_time();

      if( cbt <= _gstate2.last_ram_increase ) return;

      auto itr = _rammarket.find(ramcore_symbol.raw());
      // 64-bit product: slots * rate is a uint32 product in C++, and it wrapped once a gap with no RAM-market
      // action exceeded 2^32 / rate slots (9 hours at the old maximum rate), under-crediting the supply
      // (WCAP-SYS-2026-017).
      const uint64_t new_ram = uint64_t(cbt.slot - _gstate2.last_ram_increase.slot) * _gstate2.new_ram_per_block;
      _gstate.max_ram_size += new_ram;

      /**
       *  Increase the amount of ram for sale based upon the change in max ram size.
       */
      _rammarket.modify( itr, same_payer, [&]( auto& m ) {
         m.base.balance.amount += int64_t(new_ram);
      });
      _gstate2.last_ram_increase = cbt;
   }

   void system_contract::setramrate( uint16_t bytes_per_block ) {
      require_auth( get_self() );
      // WCAP-SYS-2026-017: any uint16_t was stored. The ceiling's derivation is on max_new_ram_per_block.
      check( bytes_per_block <= max_new_ram_per_block, "bytes_per_block cannot exceed " + std::to_string( max_new_ram_per_block ) );

      update_ram_supply();
      _gstate2.new_ram_per_block = bytes_per_block;
   }

#ifdef SYSTEM_BLOCKCHAIN_PARAMETERS
   extern "C" [[eosio::wasm_import]] void set_parameters_packed(const void*, size_t);
#endif

   void system_contract::setparams( const blockchain_parameters_t& params ) {
      require_auth( get_self() );
      (eosio::blockchain_parameters&)(_gstate) = params;
      check( 3 <= _gstate.max_authority_depth, "max_authority_depth should be at least 3" );
#ifndef SYSTEM_BLOCKCHAIN_PARAMETERS
      set_blockchain_parameters( params );
#else
      constexpr size_t param_count = 18;
      // an upper bound on the serialized size
      char buf[1 + sizeof(params) + param_count];
      datastream<char*> stream(buf, sizeof(buf));

      stream << uint8_t(17);
      stream << uint8_t(0) << params.max_block_net_usage
             << uint8_t(1) << params.target_block_net_usage_pct
             << uint8_t(2) << params.max_transaction_net_usage
             << uint8_t(3) << params.base_per_transaction_net_usage
             << uint8_t(4) << params.net_usage_leeway
             << uint8_t(5) << params.context_free_discount_net_usage_num
             << uint8_t(6) << params.context_free_discount_net_usage_den

             << uint8_t(7) << params.max_block_cpu_usage
             << uint8_t(8) << params.target_block_cpu_usage_pct
             << uint8_t(9) << params.max_transaction_cpu_usage
             << uint8_t(10) << params.min_transaction_cpu_usage

             << uint8_t(11) << params.max_transaction_lifetime
             << uint8_t(12) << params.deferred_trx_expiration_window
             << uint8_t(13) << params.max_transaction_delay
             << uint8_t(14) << params.max_inline_action_size
             << uint8_t(15) << params.max_inline_action_depth
             << uint8_t(16) << params.max_authority_depth;
      if(params.max_action_return_value_size)
      {
         stream << uint8_t(17) << params.max_action_return_value_size.value();
         ++buf[0];
      }

      set_parameters_packed(buf, stream.tellp());
#endif
   }

#ifdef SYSTEM_CONFIGURABLE_WASM_LIMITS

   // The limits on contract WebAssembly modules
   struct wasm_parameters
   {
      uint32_t max_mutable_global_bytes;
      uint32_t max_table_elements;
      uint32_t max_section_elements;
      uint32_t max_linear_memory_init;
      uint32_t max_func_local_bytes;
      uint32_t max_nested_structures;
      uint32_t max_symbol_bytes;
      uint32_t max_module_bytes;
      uint32_t max_code_bytes;
      uint32_t max_pages;
      uint32_t max_call_depth;
   };

   static constexpr wasm_parameters default_limits = {
       .max_mutable_global_bytes = 1024,
       .max_table_elements = 1024,
       .max_section_elements = 8192,
       .max_linear_memory_init = 64*1024,
       .max_func_local_bytes = 8192,
       .max_nested_structures = 1024,
       .max_symbol_bytes = 8192,
       .max_module_bytes = 20*1024*1024,
       .max_code_bytes = 20*1024*1024,
       .max_pages = 528,
       .max_call_depth = 251
   };

   static constexpr wasm_parameters high_limits = {
       .max_mutable_global_bytes = 8192,
       .max_table_elements = 8192,
       .max_section_elements = 8192,
       .max_linear_memory_init = 16*64*1024,
       .max_func_local_bytes = 8192,
       .max_nested_structures = 1024,
       .max_symbol_bytes = 8192,
       .max_module_bytes = 20*1024*1024,
       .max_code_bytes = 20*1024*1024,
       .max_pages = 528,
       .max_call_depth = 1024
   };

   extern "C" [[eosio::wasm_import]] void set_wasm_parameters_packed( const void*, size_t );

   void set_wasm_parameters( const wasm_parameters& params )
   {
      char buf[sizeof(uint32_t) + sizeof(params)] = {};
      memcpy(buf + sizeof(uint32_t), &params, sizeof(params));
      set_wasm_parameters_packed( buf, sizeof(buf) );
   }

   void system_contract::wasmcfg( const name& settings )
   {
      require_auth( get_self() );
      if( settings == "default"_n || settings == "low"_n )
      {
         set_wasm_parameters( default_limits );
      }
      else if( settings == "high"_n )
      {
         set_wasm_parameters( high_limits );
      }
      else
      {
         check(false, "Unkown configuration");
      }
   }

#endif

   void system_contract::setpriv( const name& account, uint8_t ispriv ) {
      require_auth( get_self() );
      set_privileged( account, ispriv );
   }

   void system_contract::setalimits( const name& account, int64_t ram, int64_t net, int64_t cpu ) {
      require_auth( get_self() );

      user_resources_table userres( get_self(), account.value );
      auto ritr = userres.find( account.value );
      check( ritr == userres.end(), "only supports unlimited accounts" );

      auto vitr = _voters.find( account.value );
      if( vitr != _voters.end() ) {
         bool ram_managed = has_field( vitr->flags1, voter_info::flags1_fields::ram_managed );
         bool net_managed = has_field( vitr->flags1, voter_info::flags1_fields::net_managed );
         bool cpu_managed = has_field( vitr->flags1, voter_info::flags1_fields::cpu_managed );
         check( !(ram_managed || net_managed || cpu_managed), "cannot use setalimits on an account with managed resources" );
      }

      set_resource_limits( account, ram, net, cpu );
   }

   void system_contract::setacctram( const name& account, const std::optional<int64_t>& ram_bytes ) {
      require_auth( get_self() );

      int64_t current_ram, current_net, current_cpu;
      get_resource_limits( account, current_ram, current_net, current_cpu );

      int64_t ram = 0;

      if( !ram_bytes ) {
         auto vitr = _voters.find( account.value );
         check( vitr != _voters.end() && has_field( vitr->flags1, voter_info::flags1_fields::ram_managed ),
                "RAM of account is already unmanaged" );

         user_resources_table userres( get_self(), account.value );
         auto ritr = userres.find( account.value );

         ram = ram_gift_bytes;
         if( ritr != userres.end() ) {
            ram += ritr->ram_bytes;
         }

         _voters.modify( vitr, same_payer, [&]( auto& v ) {
            v.flags1 = set_field( v.flags1, voter_info::flags1_fields::ram_managed, false );
         });
      } else {
         check( *ram_bytes >= 0, "not allowed to set RAM limit to unlimited" );

         auto vitr = _voters.find( account.value );
         if ( vitr != _voters.end() ) {
            _voters.modify( vitr, same_payer, [&]( auto& v ) {
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::ram_managed, true );
            });
         } else {
            _voters.emplace( account, [&]( auto& v ) {
               v.owner  = account;
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::ram_managed, true );
            });
         }

         ram = *ram_bytes;
      }

      set_resource_limits( account, ram, current_net, current_cpu );
   }

   void system_contract::setacctnet( const name& account, const std::optional<int64_t>& net_weight ) {
      require_auth( get_self() );

      int64_t current_ram, current_net, current_cpu;
      get_resource_limits( account, current_ram, current_net, current_cpu );

      int64_t net = 0;

      if( !net_weight ) {
         auto vitr = _voters.find( account.value );
         check( vitr != _voters.end() && has_field( vitr->flags1, voter_info::flags1_fields::net_managed ),
                "Network bandwidth of account is already unmanaged" );

         user_resources_table userres( get_self(), account.value );
         auto ritr = userres.find( account.value );

         if( ritr != userres.end() ) {
            net = ritr->net_weight.amount;
         }

         _voters.modify( vitr, same_payer, [&]( auto& v ) {
            v.flags1 = set_field( v.flags1, voter_info::flags1_fields::net_managed, false );
         });
      } else {
         check( *net_weight >= -1, "invalid value for net_weight" );

         auto vitr = _voters.find( account.value );
         if ( vitr != _voters.end() ) {
            _voters.modify( vitr, same_payer, [&]( auto& v ) {
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::net_managed, true );
            });
         } else {
            _voters.emplace( account, [&]( auto& v ) {
               v.owner  = account;
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::net_managed, true );
            });
         }

         net = *net_weight;
      }

      set_resource_limits( account, current_ram, net, current_cpu );
   }

   void system_contract::setacctcpu( const name& account, const std::optional<int64_t>& cpu_weight ) {
      require_auth( get_self() );

      int64_t current_ram, current_net, current_cpu;
      get_resource_limits( account, current_ram, current_net, current_cpu );

      int64_t cpu = 0;

      if( !cpu_weight ) {
         auto vitr = _voters.find( account.value );
         check( vitr != _voters.end() && has_field( vitr->flags1, voter_info::flags1_fields::cpu_managed ),
                "CPU bandwidth of account is already unmanaged" );

         user_resources_table userres( get_self(), account.value );
         auto ritr = userres.find( account.value );

         if( ritr != userres.end() ) {
            cpu = ritr->cpu_weight.amount;
         }

         _voters.modify( vitr, same_payer, [&]( auto& v ) {
            v.flags1 = set_field( v.flags1, voter_info::flags1_fields::cpu_managed, false );
         });
      } else {
         check( *cpu_weight >= -1, "invalid value for cpu_weight" );

         auto vitr = _voters.find( account.value );
         if ( vitr != _voters.end() ) {
            _voters.modify( vitr, same_payer, [&]( auto& v ) {
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::cpu_managed, true );
            });
         } else {
            _voters.emplace( account, [&]( auto& v ) {
               v.owner  = account;
               v.flags1 = set_field( v.flags1, voter_info::flags1_fields::cpu_managed, true );
            });
         }

         cpu = *cpu_weight;
      }

      set_resource_limits( account, current_ram, current_net, cpu );
   }

   void system_contract::activate( const eosio::checksum256& feature_digest ) {
      require_auth( get_self() );
      preactivate_feature( feature_digest );
   }

   void system_contract::logsystemfee( const name& protocol, const asset& fee, const std::string& memo ) {
      require_auth( get_self() );
   }

   void system_contract::rmvproducer( const name& producer ) {
      require_auth( get_self() );
      auto prod = _producers.find( producer.value );
      check( prod != _producers.end(), "producer not found" );
      _producers.modify( prod, same_payer, [&](auto& p) {
            p.deactivate();
         });
   }

   void system_contract::updtrevision( uint8_t revision ) {
      require_auth( get_self() );
      check( _gstate2.revision < 255, "can not increment revision" ); // prevent wrap around
      check( revision == _gstate2.revision + 1, "can only increment revision by one" );
      check( revision <= 1, // set upper bound to greatest revision supported in the code
             "specified revision is not yet supported by the code" );
      _gstate2.revision = revision;
   }

   /**
    *  Called after a new account is created. This code enforces resource-limits rules
    *  for new accounts as well as new account naming conventions.
    *
    *  Account names containing '.' symbols must have a suffix equal to the name of the creator.
    *  This allows users who buy a premium name (shorter than 12 characters with no dots) to be the only ones
    *  who can create accounts with the creator's name as a suffix.
    *
    */
   void native::newaccount( const name&       creator,
                            const name&       new_account_name,
                            ignore<authority> owner,
                            ignore<authority> active ) {

      if( creator != get_self() ) {
         uint64_t tmp = new_account_name.value >> 4;
         bool has_dot = false;

         for( uint32_t i = 0; i < 12; ++i ) {
           has_dot |= !(tmp & 0x1f);
           tmp >>= 5;
         }
         if( has_dot ) { // or is less than 12 characters
            auto suffix = new_account_name.suffix();
            if( suffix == new_account_name ) {
               name_bid_table bids(get_self(), get_self().value);
               auto current = bids.find( new_account_name.value );
               check( current != bids.end(), "no active bid for name" );
               check( current->high_bidder == creator, "only highest bidder can claim" );
               check( current->high_bid < 0, "auction for name is not closed yet" );
               bids.erase( current );
            } else {
               check( creator == suffix, "only suffix may create this account" );
            }
         }
      }

      user_resources_table  userres( get_self(), new_account_name.value );

      userres.emplace( new_account_name, [&]( auto& res ) {
        res.owner = new_account_name;
        res.net_weight = asset( 0, system_contract::get_core_symbol() );
        res.cpu_weight = asset( 0, system_contract::get_core_symbol() );
      });

      set_resource_limits( new_account_name, 0, 0, 0 );
   }

   void native::setabi( const name& acnt, const std::vector<char>& abi,
                        const binary_extension<std::string>& memo ) {
      eosio::multi_index< "abihash"_n, abi_hash >  table(get_self(), get_self().value);
      auto itr = table.find( acnt.value );
      if( itr == table.end() ) {
         table.emplace( acnt, [&]( auto& row ) {
            row.owner = acnt;
            row.hash = eosio::sha256(const_cast<char*>(abi.data()), abi.size());
         });
      } else {
         table.modify( itr, same_payer, [&]( auto& row ) {
            row.hash = eosio::sha256(const_cast<char*>(abi.data()), abi.size());
         });
      }
   }

   void system_contract::init( unsigned_int version, const symbol& core ) {
      require_auth( get_self() );
      check( version.value == 0, "unsupported version for init action" );

      auto itr = _rammarket.find(ramcore_symbol.raw());
      check( itr == _rammarket.end(), "system contract has already been initialized" );

      auto system_token_supply   = eosio::token::get_supply(token_account, core.code() );
      check( system_token_supply.symbol == core, "specified core symbol does not exist (precision mismatch)" );

      check( system_token_supply.amount > 0, "system token supply must be greater than 0" );
      _rammarket.emplace( get_self(), [&]( auto& m ) {
         m.supply.amount = 100000000000000ll;
         m.supply.symbol = ramcore_symbol;
         m.base.balance.amount = int64_t(_gstate.free_ram());
         m.base.balance.symbol = ram_symbol;
         m.quote.balance.amount = system_token_supply.amount / 1000;
         m.quote.balance.symbol = core;
      });

      // No voter row exists yet, so none is damaged: voter claims start open. Without this row
      // they are paused (see voter_claim_state), which is for chains upgraded from older code.
      voter_claim_state_singleton( get_self(), get_self().value ).set( voter_claim_state{ false }, get_self() );
   }


   void system_contract::setguildcont( const name& contract ) {
      require_auth( get_self() );
      check( is_account( contract ), "guild contract account does not exist" );
      _gstate6.guilds_contract = contract;
   }

   void system_contract::setbpscale( uint32_t scaling_factor ) {
      require_auth( get_self() );
      check( scaling_factor > 0, "scaling factor must be greater than 0" );
      _gstate6.bp_score_scaling_factor = scaling_factor;
   }

   void system_contract::setbpdefscore( uint32_t default_score ) {
      require_auth( get_self() );
      check( default_score <= max_bp_score, "default_score cannot exceed " + std::to_string( max_bp_score ) );
      _gstate6.bp_default_score = default_score;
   }

   void system_contract::setmaxprod( uint32_t max_considered_producers ) {
      require_auth( get_self() );

      check( max_considered_producers >= max_active_producers, "max_considered_producers must be at least " + std::to_string( max_active_producers ) );
      check( max_considered_producers <= 500, "max_considered_producers cannot exceed 500" );
      _gstate6.max_considered_producers = max_considered_producers;
   }

   void system_contract::setminvote( double min_producer_vote_threshold ) {
      require_auth( get_self() );
      // WCAP-SYS-2026-019: +inf passed the old `>= 0.0` check and would have excluded every
      // producer from the election (strict comparison), freezing the schedule until a second msig.
      // The same check guards setwpsstate; `+ 0.0` normalises -0.0.
      check( std::isfinite( min_producer_vote_threshold ) && min_producer_vote_threshold >= 0.0,
             "min_producer_vote_threshold must be a finite, non-negative number" );
      _gstate6.min_producer_vote_threshold = min_producer_vote_threshold + 0.0;
   }

   void system_contract::setrngrate( uint64_t rng_rate, uint64_t max_pool_rng ) {
      require_auth( get_self() );
      // Settle the interval since the last fill under the rate in force, so the new rate
      // applies from now rather than to time already served (WCAP-SYS-2026-013, as setsbratio).
      fill_buckets();
      _gstate5.rng_rate = rng_rate;
      _gstate5.max_pool_rng = max_pool_rng;
      validate_inflation_policy();   // rng_rate < RATE_DENOMINATOR (WCAP-SYS-2026-002)

      _global5.set( _gstate5, get_self() );
   }

   void system_contract::setinflation( int64_t annual_rate_bps, uint16_t producers_bps, uint16_t voters_bps, uint16_t savings_bps ) {
      require_auth( get_self() );
      // Settle under the policy in force first: distribute_tokens scales with the gap since the
      // last fill, so storing a new rate or split before settling would apply it to that gap
      // (WCAP-SYS-2026-013).
      fill_buckets();
      _gstate8.annual_rate_bps = annual_rate_bps;
      _gstate8.producers_bps   = producers_bps;
      _gstate8.voters_bps      = voters_bps;
      _gstate8.savings_bps     = savings_bps;
      validate_inflation_policy();
   }

   void system_contract::validate_inflation_policy() const {
      // Validates the stored state, not the caller's arguments, so every setter re-checks the
      // whole policy. The consequence: a stored value that predates its bound makes the other
      // setters refuse (naming the offending term) until that value is corrected first. Every
      // live mainnet value is inside its bound (checked 2026-10-22), so this is a property of
      // forks and testnets, where fixing the named term first is the recovery.
      // The policy row. Zero issuance and a zero share are both legal: every claim path already
      // fails closed on an empty bucket ("no rewards available." and friends).
      check( 0 <= _gstate8.annual_rate_bps && _gstate8.annual_rate_bps <= max_annual_rate_bps,
             "annual_rate_bps must be between 0 and " + std::to_string( max_annual_rate_bps ) );
      check( uint32_t(_gstate8.producers_bps) + _gstate8.voters_bps + _gstate8.savings_bps == uint32_t(RATE_DENOMINATOR),
             "producers_bps + voters_bps + savings_bps must equal " + std::to_string( RATE_DENOMINATOR ) );
      // The RNG carve-out, taken off the top before the shares apply. At RATE_DENOMINATOR nothing
      // would be left to split (WCAP-SYS-2026-002).
      check( _gstate5.rng_rate < uint64_t(RATE_DENOMINATOR), "rng_rate must be less than " + std::to_string( RATE_DENOMINATOR ) );
      // The standby split of the producer share (WCAP-SYS-2026-002). A standby slot can weigh at
      // most as much as an active one, and the slot list is bounded like the active schedule.
      check( _gstate4.standby_slot_weight <= PAY_SPLIT_SCALE, "ratio cannot exceed PAY_SPLIT_SCALE (" + std::to_string( PAY_SPLIT_SCALE ) + ")" );
      check( _gstate4.num_standby_slots <= max_standby_slots, "num_slots cannot exceed " + std::to_string( max_standby_slots ) );
      // The weight fill_buckets divides by is apc * PAY_SPLIT_SCALE + weight * slots, positive
      // because active_producer_count >= 1: that bound is setprodcnt's own (1..max_active_producers)
      // and the absent-row default is max_active_producers, so no check here could ever fail.
   }

   double system_contract::get_continuous_rate() const {
      // ln(1 + r), truncated to continuous_rate_precision decimals (see the constant for why):
      // 500 bps -> 0.04879 exactly, 1000 bps -> 0.09531. The truncation under-issues by less than
      // 1e-5 absolute, i.e. by a relative amount of at most 1e-5 / ln(1 + r): 0.02% at 500 bps,
      // 0.1% at 100 bps, 1% at 10 bps. A policy below ~100 bps should be read with that in mind.
      const double exact = std::log1p( double(_gstate8.annual_rate_bps) / double(RATE_DENOMINATOR) );
      return std::floor( exact * continuous_rate_precision ) / continuous_rate_precision;
   }

   int64_t system_contract::share_of( int64_t amount, uint16_t bps ) {
      // 128-bit intermediate so a long claim gap at mainnet supply cannot wrap (WCAP-SYS-2026-014).
      // floor(amount * 3000 / 10000) == floor(amount * 3 / 10), so the defaults reproduce the old
      // integer split exactly.
      return static_cast<int64_t>( (uint128_t(amount) * bps) / uint128_t(RATE_DENOMINATOR) );
   }

   void system_contract::setprodcnt( uint32_t count ) {
      require_auth( get_self() );
      check( count >= 1 && count <= max_active_producers, "count must be between 1 and " + std::to_string( max_active_producers ) );

      int delta = int(count) - int(*_gstate4.active_producer_count);
      check(delta == 1 || delta == -1, "must change by exactly ±1");

      uint32_t now = current_time_point().sec_since_epoch();
      check(now - *_gstate4.last_change_time >= *_gstate4.min_cooldown_secs, "cool-down not elapsed");

      // The count is a term of the block-pay weight, so settle the interval served under the
      // old count before storing the new one (WCAP-SYS-2026-013, as the other setters; WBP-2035).
      fill_buckets();
      _gstate4.active_producer_count = count;
      _gstate4.last_change_time = now;
      validate_inflation_policy();

      // adjust the min_bps_voting_reward accordingly
      uint32_t current_min_bps = *_gstate4.min_bps_voting_reward;
      if (current_min_bps > count) {
         _gstate4.min_bps_voting_reward = count;
      }
   }

   void system_contract::setminbpvote( uint32_t min ) {
      require_auth( get_self() );
      check( min > 0, "min_bps_voting_reward must be greater than 0" );
      check( min <= *_gstate4.active_producer_count, "min_bps_voting_reward must be less than or equal to active_producer_count" );

      _gstate4.min_bps_voting_reward = min;
   }

   ACTION system_contract::setprodctrl(uint32_t cooldown_secs) {
      require_auth(get_self());

      check( cooldown_secs >= 600, "cooldown must be at least 600 (10 minutes)" );
      _gstate4.min_cooldown_secs = cooldown_secs;
   }
} /// eosio.system
